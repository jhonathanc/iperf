#include "log.h"

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CURRENT PS3_LOG_DIRECTORY "/iperf3-current.log"
#define PREVIOUS PS3_LOG_DIRECTORY "/iperf3-previous.log"

static int fail_allocation;
void *__real_malloc(size_t size);

void *__wrap_malloc(size_t size)
{
    if (fail_allocation) {
        fail_allocation = 0;
        errno = ENOMEM;
        return NULL;
    }
    return __real_malloc(size);
}

static void *writer(void *arg)
{
    int index = *(int *)arg;
    errno = EAGAIN;
    for (int i = 0; i < 20; ++i) {
        ps3_log(PS3_LOG_INFO, "writer=%d record=%d", index, i);
        assert(errno == EAGAIN);
    }
    return NULL;
}

static char *read_log(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file);
    assert(fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    assert(length >= 0 && length <= PS3_LOG_MAX_BYTES);
    rewind(file);
    char *text = calloc(length + 1, 1);
    assert(text && fread(text, 1, length, file) == (size_t)length);
    assert(fclose(file) == 0);
    return text;
}

int main(void)
{
    assert(ps3_log_init() == 0);
    ps3_log_set_level(PS3_LOG_INFO);
    ps3_log_session();
    ps3_log_state(5);
    int indices[] = { 0, 1, 2, 3 };
    pthread_t threads[4];
    for (int i = 0; i < 4; ++i)
        assert(pthread_create(&threads[i], NULL, writer, &indices[i]) == 0);
    for (int i = 0; i < 4; ++i)
        assert(pthread_join(threads[i], NULL) == 0);

    char large[1500];
    memset(large, 'A', sizeof(large) - 1);
    large[sizeof(large) - 1] = '\0';
    ps3_log(PS3_LOG_INFO, "long=%s", large);
    fail_allocation = 1;
    errno = EDOM;
    ps3_log(PS3_LOG_INFO, "failed long=%s", large);
    assert(!fail_allocation && errno == EDOM);
    ps3_log_fprintf(stderr, "stderr capture %d\n", 33);
    ps3_log(PS3_LOG_DEBUG, "debug hidden");
    ps3_log_set_level(PS3_LOG_OFF);
    ps3_log(PS3_LOG_INFO, "off hidden");
    ps3_log_set_level(PS3_LOG_TRACE);
    ps3_log_session();
    ps3_log_state(6);
    ps3_log_close();

    char *text = read_log(CURRENT);
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 20; ++j) {
            char search[64];
            snprintf(search, sizeof(search), "writer=%d record=%d\n", i, j);
            assert(strstr(text, search));
        }
    }
    assert(strstr(text, large) && strstr(text, "stderr capture 33"));
    assert(strstr(text, "unable to allocate formatted message"));
    assert(strstr(text, "s=1 state=5") && strstr(text, "s=2 state=6 TRACE"));
    assert(!strstr(text, "hidden"));
    free(text);

    /* A new process would append to the same current file. A full file rotates. */
    assert(ps3_log_init() == 0);
    ps3_log_set_level(PS3_LOG_INFO);
    ps3_log(PS3_LOG_INFO, "appended");
    ps3_log_flush();
    text = read_log(CURRENT);
    assert(strstr(text, "appended") && strstr(text, "writer=0 record=0"));
    free(text);
    for (int i = 0; i < 12; ++i) {
        ps3_log(PS3_LOG_INFO, "rotate-%d %s", i, large);
        ps3_log_flush();
    }
    ps3_log_set_level(PS3_LOG_OFF);
    text = read_log(PREVIOUS);
    assert(strstr(text, "rotate-"));
    free(text);
    text = read_log(CURRENT);
    assert(strstr(text, "rotate-11 "));
    free(text);

    assert(unlink(CURRENT) == 0);
    assert(symlink("/dev/full", CURRENT) == 0);
    ps3_log_set_level(PS3_LOG_INFO);
    errno = EDOM;
    ps3_log(PS3_LOG_INFO, "synthetic disk full");
    ps3_log_flush();
    assert(errno == EDOM && ps3_log_disk_error() == ENOSPC);
    ps3_log_set_level(PS3_LOG_OFF);
    assert(unlink(CURRENT) == 0 && unlink(PREVIOUS) == 0 && rmdir(PS3_LOG_DIRECTORY) == 0);
    FILE *marker = fopen(PS3_LOG_DIRECTORY, "wb");
    assert(marker && fclose(marker) == 0);
    ps3_log_set_level(PS3_LOG_INFO);
    ps3_log(PS3_LOG_INFO, "synthetic unwritable path");
    ps3_log_flush();
    assert(ps3_log_disk_error() == ENOTDIR);
    ps3_log_close();
    assert(unlink(PS3_LOG_DIRECTORY) == 0);
    puts("PS3 logger host tests: OK");
}
