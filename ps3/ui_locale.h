#ifndef IPERF_PS3_UI_LOCALE_H
#define IPERF_PS3_UI_LOCALE_H

#include <stddef.h>
#include "ui_messages.h"

void ui_set_language(int system_language);
const char *ui_text(enum ui_message message);
unsigned ui_font_face(void);
void ui_format_report(const char *line, char *output, size_t size);

#endif
