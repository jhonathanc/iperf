#ifndef IPERF_PS3_SCREEN_H
#define IPERF_PS3_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

enum { SCREEN_WIDTH = 640, SCREEN_HEIGHT = 360 };

enum screen_pad_symbol {
    SCREEN_PAD_CROSS,
    SCREEN_PAD_SQUARE,
    SCREEN_PAD_CIRCLE,
    SCREEN_PAD_TRIANGLE,
    SCREEN_PAD_LEFT,
    SCREEN_PAD_RIGHT,
    SCREEN_PAD_UP,
    SCREEN_PAD_DOWN,
};

bool screen_init(void);
void screen_close(void);
void screen_rect(int x, int y, int w, int h, uint32_t color);
void screen_text(int x, int y, int width, int size, uint32_t color, unsigned face, const char *text);
void screen_pad_icon(int x, int y, enum screen_pad_symbol symbol,
                     uint32_t foreground, uint32_t background);
bool screen_present(void);

#endif
