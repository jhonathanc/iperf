#include "log.h"

#include <platform.h>

#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef PS3_LOG_DIRECTORY
#define PS3_LOG_DIRECTORY "/dev_hdd0/game/IPERF0003/USRDIR/logs"
#endif
#ifndef PS3_LOG_MAX_BYTES
#define PS3_LOG_MAX_BYTES (2 * 1024 * 1024)
#endif

static const char current_path[] = PS3_LOG_DIRECTORY "/iperf3-current.log";
static const char previous_path[] = PS3_LOG_DIRECTORY "/iperf3-previous.log";
static _Atomic int level_now;
static _Atomic int disk_error;
static _Atomic int session;
static _Atomic int state;
static sys_lwmutex_t mutex;
static FILE *file;
static size_t file_size;
static char pending[PS3_LOG_MAX_BYTES < 32 * 1024 ? PS3_LOG_MAX_BYTES : 32 * 1024];
static size_t pending_size;
static int ready, at_line_start = 1;
static int64_t boot_us;
static long long boot_utc;

static void disk_failed(const char *operation, int error)
{
    if (!error)
        error = EIO;
    atomic_store(&disk_error, error);
    fprintf(stderr, "iperf3 log: %s: errno=%d (%s)\n", operation, error, strerror(error));
}

static void close_file(void)
{
    errno = 0;
    if (file && fclose(file) != 0)
        disk_failed("fclose", errno);
    file = NULL;
}

static int open_file(void)
{
    struct stat info;
    if (mkdir(PS3_LOG_DIRECTORY, 0755) < 0 && errno != EEXIST) {
        disk_failed("mkdir", errno);
        return -1;
    }
    if (stat(current_path, &info) == 0)
        file_size = info.st_size;
    else if (errno == ENOENT)
        file_size = 0;
    else {
        disk_failed("stat", errno);
        return -1;
    }
    file = fopen(current_path, "ab");
    if (!file) {
        disk_failed("fopen", errno);
        return -1;
    }
    return 0;
}

static void flush_locked(void)
{
    if (!pending_size || atomic_load(&disk_error))
        return;
    if (!file && open_file() < 0)
        goto discard;
    if (file_size + pending_size > PS3_LOG_MAX_BYTES) {
        close_file();
        if (atomic_load(&disk_error))
            goto discard;
        if (rename(current_path, previous_path) < 0) {
            /* Some filesystems require removing the destination before rename. */
            if (errno != EEXIST || unlink(previous_path) < 0 ||
                rename(current_path, previous_path) < 0) {
                disk_failed("rotate", errno);
                goto discard;
            }
        }
        if (open_file() < 0)
            goto discard;
    }
    errno = 0;
    if (fwrite(pending, 1, pending_size, file) != pending_size || fflush(file) != 0) {
        disk_failed("write/flush", errno);
        close_file();
    } else {
        file_size += pending_size;
    }
discard:
    pending_size = 0;
}

static void append(const char *text, size_t length)
{
    while (length && !atomic_load(&disk_error)) {
        size_t space = sizeof(pending) - pending_size;
        size_t size = length < space ? length : space;
        memcpy(pending + pending_size, text, size);
        pending_size += size;
        text += size;
        length -= size;
        if (pending_size == sizeof(pending))
            flush_locked();
    }
}

int ps3_log_init(void)
{
    int result = ps3_mutex_init(&mutex);
    ready = result == 0;
    if (result)
        atomic_store(&disk_error, EIO);
    boot_us = sysGetSystemTime();
    boot_utc = (long long)time(NULL);
    return result;
}

void ps3_log_flush(void)
{
    int saved = errno;
    if (ready) {
        sysLwMutexLock(&mutex, 0);
        flush_locked();
        sysLwMutexUnlock(&mutex);
    }
    errno = saved;
}

void ps3_log_set_level(enum ps3_log_level level)
{
    int saved = errno;
    if (ready) {
        sysLwMutexLock(&mutex, 0);
        flush_locked();
        if (level == PS3_LOG_OFF) {
            close_file();
            at_line_start = 1;
        } else if (atomic_load(&level_now) == PS3_LOG_OFF) {
            atomic_store(&disk_error, 0);
        }
        atomic_store(&level_now, level);
        sysLwMutexUnlock(&mutex);
    }
    errno = saved;
}

void ps3_log_close(void)
{
    int saved = errno;
    if (ready) {
        ps3_log_set_level(PS3_LOG_OFF);
        sysLwMutexDestroy(&mutex);
        ready = 0;
    }
    errno = saved;
}

int ps3_log_enabled(enum ps3_log_level level)
{
    return atomic_load(&level_now) >= (int)level && !atomic_load(&disk_error);
}

int ps3_log_disk_error(void)
{
    return atomic_load(&disk_error);
}

void ps3_log_session(void)
{
    atomic_fetch_add(&session, 1);
    atomic_store(&state, 0);
}

void ps3_log_state(int value)
{
    atomic_store(&state, value);
    ps3_log(PS3_LOG_TRACE, "state=%d", value);
}

static void record(enum ps3_log_level level, const char *text, size_t length, int event)
{
    int saved = errno;
    if (ps3_log_enabled(level)) {
        static const char *const names[] = { "", "INFO", "DEBUG", "TRACE" };
        sysLwMutexLock(&mutex, 0);
        if (ps3_log_enabled(level)) {
            if (event && !at_line_start) {
                append("\n", 1);
                at_line_start = 1;
            }
            while (length) {
                if (at_line_start) {
                    char prefix[128];
                    int size = snprintf(prefix, sizeof(prefix),
                        "[boot=%lld/%lld +%lldms s=%d state=%d %s] ", boot_utc,
                        (long long)boot_us, (long long)(sysGetSystemTime() - boot_us) / 1000,
                        atomic_load(&session), atomic_load(&state), names[level]);
                    if (size > 0 && (size_t)size < sizeof(prefix))
                        append(prefix, size);
                }
                const char *nl = memchr(text, '\n', length);
                size_t size = nl ? (size_t)(nl - text) + 1 : length;
                append(text, size);
                text += size;
                length -= size;
                at_line_start = nl != NULL;
            }
            if (event && !at_line_start) {
                append("\n", 1);
                at_line_start = 1;
            }
        }
        sysLwMutexUnlock(&mutex);
    }
    errno = saved;
}

void ps3_log_output(const char *text, size_t length)
{
    record(PS3_LOG_INFO, text, length, 0);
}

static void record_format(enum ps3_log_level level, const char *format, va_list args, int event)
{
    char small[512];
    char *text = small;
    va_list copy;
    va_copy(copy, args);
    int length = vsnprintf(small, sizeof(small), format, copy);
    va_end(copy);
    if (length < 0)
        return;
    if ((size_t)length >= sizeof(small)) {
        text = malloc((size_t)length + 1);
        if (!text) {
            const char message[] = "log: unable to allocate formatted message\n";
            record(PS3_LOG_INFO, message, sizeof(message) - 1, 1);
            return;
        }
        va_copy(copy, args);
        vsnprintf(text, (size_t)length + 1, format, copy);
        va_end(copy);
    }
    record(level, text, length, event);
    if (text != small)
        free(text);
}

void ps3_log(enum ps3_log_level level, const char *format, ...)
{
    if (!ps3_log_enabled(level))
        return;
    int saved = errno;
    va_list args;
    va_start(args, format);
    record_format(level, format, args, 1);
    va_end(args);
    errno = saved;
}

int ps3_log_vfprintf(FILE *stream, const char *format, va_list args)
{
    int saved = errno;
    if ((stream == stdout || stream == stderr) && ps3_log_enabled(PS3_LOG_INFO))
        record_format(PS3_LOG_INFO, format, args, 0);
    errno = saved;
    return vfprintf(stream, format, args);
}

int ps3_log_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = ps3_log_vfprintf(stdout, format, args);
    va_end(args);
    return result;
}

int ps3_log_fprintf(FILE *stream, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = ps3_log_vfprintf(stream, format, args);
    va_end(args);
    return result;
}

int ps3_log_puts(const char *text)
{
    record(PS3_LOG_INFO, text, strlen(text), 1);
    return puts(text);
}

int ps3_log_fputs(const char *text, FILE *stream)
{
    if (stream == stdout || stream == stderr)
        ps3_log_output(text, strlen(text));
    return fputs(text, stream);
}

void ps3_log_perror(const char *text)
{
    int saved = errno;
    ps3_log(PS3_LOG_INFO, "%s: errno=%d (%s)", text ? text : "", saved, strerror(saved));
    errno = saved;
    perror(text);
    errno = saved;
}
