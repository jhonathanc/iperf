#include "screen.h"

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

void screen_rect(int x, int y, int w, int h, uint32_t color)
{
    int x0 = viewport_x + x * viewport_w / SCREEN_WIDTH;
    int y0 = viewport_y + y * viewport_h / SCREEN_HEIGHT;
    int x1 = viewport_x + (x + w) * viewport_w / SCREEN_WIDTH;
    int y1 = viewport_y + (y + h) * viewport_h / SCREEN_HEIGHT;
    if (x1 > width) x1 = width;
    if (y1 > height) y1 = height;
    for (int row = y0; row < y1; row++) {
        uint32_t *pixel = canvas + row * width + x0;
        for (int col = x0; col < x1; col++)
            *pixel++ = color;
    }
}

/* Five-column bitmap characters. Lowercase output is displayed in uppercase. */
static const uint8_t glyphs[96][7] = {
    ['!' - 32] = {4,4,4,4,4,0,4},
    ['%' - 32] = {25,25,2,4,8,19,19},
    ['(' - 32] = {2,4,8,8,8,4,2},
    [')' - 32] = {8,4,2,2,2,4,8},
    ['+' - 32] = {0,4,4,31,4,4,0},
    [',' - 32] = {0,0,0,0,0,4,8},
    ['-' - 32] = {0,0,0,31,0,0,0},
    ['.' - 32] = {0,0,0,0,0,0,4},
    ['/' - 32] = {1,2,2,4,8,8,16},
    ['0' - 32] = {14,17,19,21,25,17,14},
    ['1' - 32] = {4,12,4,4,4,4,14},
    ['2' - 32] = {14,17,1,2,4,8,31},
    ['3' - 32] = {30,1,1,14,1,1,30},
    ['4' - 32] = {2,6,10,18,31,2,2},
    ['5' - 32] = {31,16,16,30,1,1,30},
    ['6' - 32] = {14,16,16,30,17,17,14},
    ['7' - 32] = {31,1,2,4,8,8,8},
    ['8' - 32] = {14,17,17,14,17,17,14},
    ['9' - 32] = {14,17,17,15,1,1,14},
    [':' - 32] = {0,4,0,0,4,0,0},
    ['<' - 32] = {1,2,4,8,4,2,1},
    ['=' - 32] = {0,0,31,0,31,0,0},
    ['>' - 32] = {16,8,4,2,4,8,16},
    ['?' - 32] = {14,17,1,2,4,0,4},
    ['A' - 32] = {14,17,17,31,17,17,17},
    ['B' - 32] = {30,17,17,30,17,17,30},
    ['C' - 32] = {14,17,16,16,16,17,14},
    ['D' - 32] = {30,17,17,17,17,17,30},
    ['E' - 32] = {31,16,16,30,16,16,31},
    ['F' - 32] = {31,16,16,30,16,16,16},
    ['G' - 32] = {14,17,16,23,17,17,15},
    ['H' - 32] = {17,17,17,31,17,17,17},
    ['I' - 32] = {14,4,4,4,4,4,14},
    ['J' - 32] = {7,2,2,2,2,18,12},
    ['K' - 32] = {17,18,20,24,20,18,17},
    ['L' - 32] = {16,16,16,16,16,16,31},
    ['M' - 32] = {17,27,21,21,17,17,17},
    ['N' - 32] = {17,25,21,19,17,17,17},
    ['O' - 32] = {14,17,17,17,17,17,14},
    ['P' - 32] = {30,17,17,30,16,16,16},
    ['Q' - 32] = {14,17,17,17,21,18,13},
    ['R' - 32] = {30,17,17,30,20,18,17},
    ['S' - 32] = {15,16,16,14,1,1,30},
    ['T' - 32] = {31,4,4,4,4,4,4},
    ['U' - 32] = {17,17,17,17,17,17,14},
    ['V' - 32] = {17,17,17,17,17,10,4},
    ['W' - 32] = {17,17,17,21,21,21,10},
    ['X' - 32] = {17,17,10,4,10,17,17},
    ['Y' - 32] = {17,17,10,4,4,4,4},
    ['Z' - 32] = {31,1,2,4,8,16,31},
    ['[' - 32] = {14,8,8,8,8,8,14},
    [']' - 32] = {14,2,2,2,2,2,14},
    ['_' - 32] = {0,0,0,0,0,0,31},
    ['#' - 32] = {10,10,31,10,31,10,10},
};

void screen_text(int x, int y, int scale, uint32_t color, const char *text)
{
    for (; *text && x + 5 * scale <= SCREEN_WIDTH - 28; text++, x += 6 * scale) {
        unsigned char c = *text;
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        if (c < ' ' || c > '~')
            c = '?';

        const uint8_t *glyph = glyphs[c - ' '];
        for (int row = 0; row < 7; row++)
            for (int col = 0; col < 5; col++)
                if (glyph[row] & (16 >> col))
                    screen_rect(x + col * scale, y + row * scale, scale, scale, color);
    }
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
