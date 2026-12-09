#ifndef IPERF_PS3_UI_FONT_H
#define IPERF_PS3_UI_FONT_H

#include <stdbool.h>
#include <stdint.h>

typedef void (*ui_paint_run)(void *context, int x, int y, int width, unsigned coverage);

int ui_text_width(const char *text, int size, unsigned face);
int ui_fit_size(const char *text, int preferred, int width, unsigned face);
void ui_paint_text(const char *text, int size, unsigned face, int width,
                   ui_paint_run paint, void *context);

#endif
