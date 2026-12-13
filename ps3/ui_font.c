#include "ui_font.h"

#include <stddef.h>

struct ui_glyph {
    uint32_t key;
    unsigned offset;
    int8_t left, top;
    uint8_t width, height, advance;
};

#include "assets/glyphs.inc"

struct ui_font {
    int size;
    const struct ui_glyph *glyphs;
    size_t length;
    const unsigned char *pixels;
};

#define FONT(size) {size, glyphs_##size, sizeof(glyphs_##size) / sizeof(*glyphs_##size), pixels_##size}
static const struct ui_font fonts[] = {FONT(10), FONT(12), FONT(15), FONT(28)};

static const struct ui_font *find_font(int size)
{
    for (size_t i = sizeof(fonts) / sizeof(*fonts); i > 1; --i)
        if (size >= fonts[i - 1].size)
            return &fonts[i - 1];
    return &fonts[0];
}

static uint32_t utf8_next(const char **text)
{
    const unsigned char *p = (const unsigned char *)*text;
    unsigned byte = *p++;
    *text = (const char *)p;
    if (byte < 0x80)
        return byte;

    unsigned n = byte >= 0xf0 && byte <= 0xf4 ? 3 : byte >= 0xe0 && byte <= 0xef ? 2 :
                 byte >= 0xc2 && byte <= 0xdf ? 1 : 0;
    if (!n)
        return '?';
    uint32_t cp = byte & (0x7f >> (n + 1));
    for (unsigned i = 0; i < n; ++i) {
        if ((p[i] & 0xc0) != 0x80)
            return '?';
        cp = cp << 6 | (p[i] & 0x3f);
    }
    static const uint32_t minimum[] = {0, 0x80, 0x800, 0x10000};
    if (cp < minimum[n] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
        return '?';
    *text = (const char *)(p + n);
    return cp;
}

static const struct ui_glyph *find_glyph(const struct ui_font *font, uint32_t key)
{
    size_t first = 0, last = font->length;
    while (first < last) {
        size_t mid = first + (last - first) / 2;
        if (font->glyphs[mid].key == key)
            return &font->glyphs[mid];
        if (font->glyphs[mid].key < key)
            first = mid + 1;
        else
            last = mid;
    }
    return NULL;
}

static const struct ui_glyph *glyph_for(const struct ui_font *font, uint32_t cp, unsigned face)
{
    const struct ui_glyph *glyph = cp >= 0x3000 && face ? find_glyph(font, face << 21 | cp) : NULL;
    if (!glyph)
        glyph = find_glyph(font, cp);
    return glyph ? glyph : find_glyph(font, '?');
}

int ui_text_width(const char *text, int size, unsigned face)
{
    const struct ui_font *font = find_font(size);
    int width = 0;
    while (*text)
        width += glyph_for(font, utf8_next(&text), face)->advance;
    return width;
}

int ui_fit_size(const char *text, int preferred, int width, unsigned face)
{
    const struct ui_font *font = find_font(preferred);
    while (font != fonts && ui_text_width(text, font->size, face) > width)
        --font;
    return font->size;
}

static unsigned mask_pixel(const unsigned char *pixels, unsigned offset)
{
    return (pixels[offset / 4] >> ((offset % 4) * 2)) & 3;
}

void ui_paint_text(const char *text, int size, unsigned face, int width,
                   ui_paint_run paint, void *context)
{
    const struct ui_font *font = find_font(size);
    int x = 0;
    while (*text) {
        const struct ui_glyph *glyph = glyph_for(font, utf8_next(&text), face);
        if (x + glyph->advance > width)
            break;
        int right = glyph->width;
        int first = x + glyph->left < 0 ? -(x + glyph->left) : 0;
        if (x + glyph->left + right > width)
            right = width - x - glyph->left;
        for (int y = 0; y < glyph->height; ++y) {
            const unsigned char *pixels = font->pixels + glyph->offset;
            unsigned start = y * glyph->width;
            for (int left = first; left < right;) {
                unsigned coverage = mask_pixel(pixels, start + left);
                int end = left + 1;
                while (end < right && mask_pixel(pixels, start + end) == coverage)
                    ++end;
                if (coverage)
                    paint(context, x + glyph->left + left, font->size - 1 + glyph->top + y,
                          end - left, coverage);
                left = end;
            }
        }
        x += glyph->advance;
    }
}
