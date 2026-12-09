#include "screen.h"
#include "ui_font.h"

#include <lv2/systime.h>
#include <malloc.h>
#include <rsx/rsx.h>
#include <stdlib.h>
#include <string.h>
#if __has_include(<sysutil/video_out.h>)
#include <sysutil/video_out.h>
#else
#include <sysutil/video.h>
#define videoOutState videoState
#define videoOutResolution videoResolution
#define videoOutConfiguration videoConfiguration
#define videoOutGetState videoGetState
#define videoOutGetResolution videoGetResolution
#define videoOutConfigure videoConfigure
#define VIDEO_OUT_BUFFER_FORMAT_XRGB VIDEO_BUFFER_FORMAT_XRGB
#endif
#include <unistd.h>

#define RSX_IO_SIZE (1024 * 1024)
#define FLIP_TIMEOUT_US 500000

static void *io_buffer;
static gcmContextData *context;
static uint32_t *framebuffers[2];
static uint32_t *canvas;
static int width, height, frame;
static bool flip_pending;
static int viewport_x, viewport_y, viewport_w, viewport_h;

static bool wait_flip(void)
{
    if (!flip_pending)
        return true;

    int64_t deadline = sysGetSystemTime() + FLIP_TIMEOUT_US;
    while (gcmGetFlipStatus() != 0) {
        if (sysGetSystemTime() >= deadline)
            return false;
        usleep(200);
    }
    flip_pending = false;
    return true;
}

bool screen_init(void)
{
    videoOutState state;
    videoOutResolution resolution;
    if (videoOutGetState(0, 0, &state) != 0 ||
        videoOutGetResolution(state.displayMode.resolution, &resolution) != 0 ||
        !resolution.width || !resolution.height)
        return false;

    width = resolution.width;
    height = resolution.height;
    viewport_w = width;
    viewport_h = height;
    if (width * SCREEN_HEIGHT > height * SCREEN_WIDTH)
        viewport_w = height * SCREEN_WIDTH / SCREEN_HEIGHT;
    else
        viewport_h = width * SCREEN_HEIGHT / SCREEN_WIDTH;
    viewport_x = (width - viewport_w) / 2;
    viewport_y = (height - viewport_h) / 2;

    size_t size = width * height * sizeof(uint32_t);
    canvas = calloc(1, size);
    io_buffer = memalign(RSX_IO_SIZE, RSX_IO_SIZE);
    if (!canvas || !io_buffer)
        goto fail;
    if (rsxInit(&context, 64 * 1024, RSX_IO_SIZE, io_buffer) != 0)
        goto fail;

    videoOutConfiguration config = {
        .resolution = state.displayMode.resolution,
        .format = VIDEO_OUT_BUFFER_FORMAT_XRGB,
        .aspect = state.displayMode.aspect,
        .pitch = width * sizeof(uint32_t),
    };
    if (videoOutConfigure(0, &config, NULL, 1) != 0)
        goto fail;
    gcmSetFlipMode(GCM_FLIP_VSYNC);

    for (unsigned i = 0; i < 2; i++) {
        uint32_t offset;
        framebuffers[i] = rsxMemalign(64, size);
        if (!framebuffers[i] || rsxAddressToOffset(framebuffers[i], &offset) != 0 ||
            gcmSetDisplayBuffer(i, offset, config.pitch, width, height) != 0)
            goto fail;
        memset(framebuffers[i], 0, size);
    }
    return true;

fail:
    screen_close();
    return false;
}

void screen_close(void)
{
    free(canvas);
    /* Leave in-flight RSX resources for the process teardown if a flip stalls. */
    if (!wait_flip())
        return;
    if (context) {
        rsxFinish(context, 1);
        for (unsigned i = 0; i < 2; i++)
            if (framebuffers[i])
                rsxFree(framebuffers[i]);
    }
    free(io_buffer);
}

/* Each glyph pixel is represented by one of four coverage levels. */
static uint32_t blend(uint32_t front, uint32_t back, unsigned coverage)
{
    uint32_t color = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned a = (front >> shift) & 255;
        unsigned b = (back >> shift) & 255;
        color |= ((a * coverage + b * (3 - coverage) + 1) / 3) << shift;
    }
    return color;
}

static void fill_rect(int x, int y, int w, int h, uint32_t color, unsigned coverage)
{
    int x0 = viewport_x + x * viewport_w / SCREEN_WIDTH;
    int y0 = viewport_y + y * viewport_h / SCREEN_HEIGHT;
    int x1 = viewport_x + (x + w) * viewport_w / SCREEN_WIDTH;
    int y1 = viewport_y + (y + h) * viewport_h / SCREEN_HEIGHT;
    if (x0 < viewport_x) x0 = viewport_x;
    if (y0 < viewport_y) y0 = viewport_y;
    if (x1 > viewport_x + viewport_w) x1 = viewport_x + viewport_w;
    if (y1 > viewport_y + viewport_h) y1 = viewport_y + viewport_h;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int row = y0; row < y1; row++) {
        uint32_t *pixel = canvas + row * width + x0;
        for (int col = x0; col < x1; col++, pixel++)
            *pixel = coverage == 3 ? color : blend(color, *pixel, coverage);
    }
}

void screen_rect(int x, int y, int w, int h, uint32_t color)
{
    fill_rect(x, y, w, h, color, 3);
}

struct text_position {
    int x, y;
    uint32_t color;
};

static void draw_text_run(void *opaque, int x, int y, int span, unsigned coverage)
{
    const struct text_position *position = opaque;
    fill_rect(position->x + x, position->y + y, span, 1, position->color, coverage);
}

void screen_text(int x, int y, int width, int size, uint32_t color, unsigned face,
                 const char *text)
{
    struct text_position position = {x, y, color};
    ui_paint_text(text, ui_fit_size(text, size, width, face), face, width,
                  draw_text_run, &position);
}

/* Original 12 x 12 silhouettes. Each row stores two coverage bits per pixel,
 * with the leftmost pixel in the lowest bits. */
static const uint32_t pad_icons[][12] = {
    [SCREEN_PAD_CROSS] = {
        0x000000, 0x040010, 0x1e00b4, 0x0b82e0, 0x02eb80, 0x00be00,
        0x00be00, 0x02eb80, 0x0b82e0, 0x1e00b4, 0x040010, 0x000000,
    },
    [SCREEN_PAD_SQUARE] = {
        0x000000, 0x2ffff8, 0x3ffffc, 0x3c003c, 0x3c003c, 0x3c003c,
        0x3c003c, 0x3c003c, 0x3c003c, 0x3ffffc, 0x2ffff8, 0x000000,
    },
    [SCREEN_PAD_CIRCLE] = {
        0x000000, 0x01ff40, 0x0bebe0, 0x1e00b4, 0x3c003c, 0x38002c,
        0x38002c, 0x3c003c, 0x1e00b4, 0x0bebe0, 0x01ff40, 0x000000,
    },
    [SCREEN_PAD_TRIANGLE] = {
        0x001400, 0x003c00, 0x00be00, 0x01ff40, 0x02d780, 0x0782d0,
        0x0f00f0, 0x1e00b4, 0x3d007c, 0xbffffe, 0x6aaaa9, 0x000000,
    },
    [SCREEN_PAD_LEFT] = {
        0x000000, 0x004000, 0x01e000, 0x00b800, 0x002e00, 0x000b80,
        0x000b80, 0x002e00, 0x00b800, 0x01e000, 0x004000, 0x000000,
    },
    [SCREEN_PAD_RIGHT] = {
        0x000000, 0x000100, 0x000b40, 0x002e00, 0x00b800, 0x02e000,
        0x02e000, 0x00b800, 0x002e00, 0x000b40, 0x000100, 0x000000,
    },
    [SCREEN_PAD_UP] = {
        0x000000, 0x000000, 0x000000, 0x002800, 0x00be00, 0x02eb80,
        0x0b82e0, 0x1e00b4, 0x040010, 0x000000, 0x000000, 0x000000,
    },
    [SCREEN_PAD_DOWN] = {
        0x000000, 0x000000, 0x000000, 0x040010, 0x1e00b4, 0x0b82e0,
        0x02eb80, 0x00be00, 0x002800, 0x000000, 0x000000, 0x000000,
    },
};

void screen_pad_icon(int x, int y, enum screen_pad_symbol symbol,
                     uint32_t foreground, uint32_t background)
{
    uint32_t colors[4] = {0, 0, 0, foreground};
    for (unsigned shift = 0; shift < 24; shift += 8) {
        unsigned front = (foreground >> shift) & 0xff;
        unsigned back = (background >> shift) & 0xff;
        colors[1] |= ((front + 2 * back + 1) / 3) << shift;
        colors[2] |= ((2 * front + back + 1) / 3) << shift;
    }
    for (int row = 0; row < 12; row++) {
        uint32_t pixels = pad_icons[symbol][row];
        for (int col = 0; pixels; col++, pixels >>= 2) {
            unsigned coverage = pixels & 3;
            if (coverage)
                screen_rect(x + col, y + row, 1, 1, colors[coverage]);
        }
    }
}

bool screen_present(void)
{
    if (!wait_flip())
        return false;
    memcpy(framebuffers[frame], canvas, width * height * sizeof(uint32_t));
    gcmResetFlipStatus();
    if (gcmSetFlip(context, frame) != 0)
        return false;
    rsxFlushBuffer(context);
    flip_pending = true;
    frame ^= 1;
    return wait_flip();
}
