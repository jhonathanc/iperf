#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static int injected, streams_opened, window_set;
static unsigned char seen_socket[4096];

static int remember(int fd)
{
    if (fd >= 0 && (size_t)fd < sizeof(seen_socket))
        seen_socket[fd] = 1;
    return fd;
}

static int fail(const char *operation, int armed)
{
    const char *target = getenv("IPERF_TEST_FAULT");
    if (injected || !armed || !target || strcmp(target, operation) != 0)
        return 0;
    injected = 1;
    const char message[] = "injected fault\n";
    write(STDERR_FILENO, message, sizeof(message) - 1);
    errno = ENOBUFS;
    return 1;
}

int socket(int domain, int type, int protocol)
{
    int (*real)(int, int, int) = dlsym(RTLD_NEXT, "socket");
    if (domain == AF_INET && type == SOCK_STREAM && fail("socket", ++streams_opened == 2))
        return -1;
    return remember(real(domain, type, protocol));
}

int accept(int fd, struct sockaddr *address, socklen_t *length)
{
    int (*real)(int, struct sockaddr *, socklen_t *) = dlsym(RTLD_NEXT, "accept");
    return fail("accept", 1) ? -1 : remember(real(fd, address, length));
}

int bind(int fd, const struct sockaddr *address, socklen_t length)
{
    int (*real)(int, const struct sockaddr *, socklen_t) = dlsym(RTLD_NEXT, "bind");
    return fail("bind", window_set) ? -1 : real(fd, address, length);
}

int listen(int fd, int backlog)
{
    int (*real)(int, int) = dlsym(RTLD_NEXT, "listen");
    return fail("listen", window_set) ? -1 : real(fd, backlog);
}

int setsockopt(int fd, int level, int option, const void *value, socklen_t length)
{
    int (*real)(int, int, int, const void *, socklen_t) = dlsym(RTLD_NEXT, "setsockopt");
    if (level == SOL_SOCKET && option == SO_RCVBUF && length == sizeof(int)) {
        int requested;
        memcpy(&requested, value, sizeof(requested));
        if (requested == 256 * 1024) {
            window_set = 1;
            if (fail("setsockopt", 1))
                return -1;
        }
    }
    return real(fd, level, option, value, length);
}

int getsockopt(int fd, int level, int option, void *value, socklen_t *length)
{
    int (*real)(int, int, int, void *, socklen_t *) = dlsym(RTLD_NEXT, "getsockopt");
    if (level == SOL_SOCKET && option == SO_SNDBUF && fail("getsockopt", window_set))
        return -1;
    return real(fd, level, option, value, length);
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    int (*real)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *) =
        dlsym(RTLD_NEXT, "pthread_create");
    return fail("thread", 1) ? EAGAIN : real(thread, attr, fn, arg);
}

int close(int fd)
{
    int (*real)(int) = dlsym(RTLD_NEXT, "close");
    int result = real(fd);
    int original = errno;
    if (result < 0 && original == EBADF && fd >= 0 &&
        (size_t)fd < sizeof(seen_socket) && seen_socket[fd]) {
        const char message[] = "close used an invalid fd\n";
        write(STDERR_FILENO, message, sizeof(message) - 1);
    }
    errno = original;
    return result;
}
