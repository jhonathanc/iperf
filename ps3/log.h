#ifndef IPERF_PS3_LOG_H
#define IPERF_PS3_LOG_H

#include <stdio.h>
#include <stddef.h>
#include <stdarg.h>

enum ps3_log_level { PS3_LOG_OFF, PS3_LOG_INFO, PS3_LOG_DEBUG, PS3_LOG_TRACE };

int ps3_log_init(void);
void ps3_log_close(void);
void ps3_log_flush(void);
void ps3_log_set_level(enum ps3_log_level level);
int ps3_log_enabled(enum ps3_log_level level);
int ps3_log_disk_error(void);
void ps3_log_session(void);
void ps3_log_state(int state);
void ps3_log_output(const char *text, size_t length);
void ps3_log(enum ps3_log_level level, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
int ps3_log_printf(const char *format, ...) __attribute__((format(printf, 1, 2)));
int ps3_log_fprintf(FILE *stream, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
int ps3_log_vfprintf(FILE *stream, const char *format, va_list args);
int ps3_log_puts(const char *text);
int ps3_log_fputs(const char *text, FILE *stream);
void ps3_log_perror(const char *text);

#endif
