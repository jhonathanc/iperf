#include "platform.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <lv2/systime.h>
#include <lv2/thread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

/* Call the SDK functions from this translation unit. */
#undef accept
#undef poll
#undef socket

enum { STOP_POLL_MS = 50, SOCKET_TIMEOUT_MS = 5000 };

static atomic_bool stop_requested;

void ps3_set_stop(bool stop)
{
    atomic_store(&stop_requested, stop);
}

bool ps3_stop_requested(void)
{
    return atomic_load(&stop_requested);
}

static int check_socket(int fd)
{
    if (fd >= 0 && SOCKET_FD(fd) >= FD_SETSIZE) {
        close(fd);
        errno = EMFILE;
        return -1;
    }
    return fd;
}

int ps3_socket(int family, int type, int protocol)
{
    return check_socket(socket(family, type, protocol));
}

int ps3_accept(int fd, struct sockaddr *address, socklen_t *len)
{
    return check_socket(accept(fd, address, len));
}

int ps3_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    const int64_t deadline = timeout < 0 ? INT64_MAX :
                             sysGetSystemTime() + (int64_t)timeout * 1000;

    do {
        if (ps3_stop_requested()) {
            errno = ECANCELED;
            return -1;
        }

        int wait_ms = STOP_POLL_MS;
        if (timeout >= 0) {
            int64_t remaining = deadline - sysGetSystemTime();
            if (remaining <= 0)
                wait_ms = 0;
            else if (remaining < STOP_POLL_MS * 1000)
                wait_ms = (remaining + 999) / 1000;
        }

        int ready = poll(fds, count, wait_ms);
        if (ready != 0)
            return ready;
    } while (sysGetSystemTime() < deadline);

    return 0;
}

int ps3_select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *errorfds,
               struct timeval *timeout)
{
    struct pollfd descriptors[FD_SETSIZE];
    nfds_t count = 0;
    int max_fd = SOCKET_FD(nfds);

    if (max_fd > FD_SETSIZE)
        max_fd = FD_SETSIZE;
    for (int fd = 0; fd < max_fd; fd++) {
        short events = 0;
        if (readfds && FD_ISSET(fd, readfds))
            events |= POLLIN;
        if (writefds && FD_ISSET(fd, writefds))
            events |= POLLOUT;
        if (errorfds && FD_ISSET(fd, errorfds))
            events |= POLLPRI;
        if (events)
            descriptors[count++] = (struct pollfd){ .fd = fd, .events = events };
    }

    int wait_ms = -1;
    if (timeout) {
        int64_t ms = (int64_t)timeout->tv_sec * 1000 + (timeout->tv_usec + 999) / 1000;
        wait_ms = ms > INT_MAX ? INT_MAX : (int)ms;
    }
    int ready = ps3_poll(descriptors, count, wait_ms);
    if (ready < 0)
        return ready;

    if (readfds) FD_ZERO(readfds);
    if (writefds) FD_ZERO(writefds);
    if (errorfds) FD_ZERO(errorfds);
    for (nfds_t i = 0; i < count; i++) {
        const struct pollfd *item = &descriptors[i];
        if (item->revents & POLLNVAL) {
            errno = EBADF;
            return -1;
        }
        if (readfds && (item->events & POLLIN) &&
            (item->revents & (POLLIN | POLLERR | POLLHUP)))
            FD_SET(item->fd, readfds);
        if (writefds && (item->events & POLLOUT) &&
            (item->revents & (POLLOUT | POLLERR | POLLHUP)))
            FD_SET(item->fd, writefds);
        if (errorfds && (item->revents & POLLPRI))
            FD_SET(item->fd, errorfds);
    }
    return ready;
}

int ps3_connect_error(int fd, int *error)
{
    socklen_t len = sizeof(*error);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, error, &len) < 0)
        return -1;
    /* SO_ERROR uses the GameOS error namespace. */
    switch (*error) {
    case 0: break;
    case NET_ECONNREFUSED: *error = ECONNREFUSED; break;
    case NET_ETIMEDOUT: *error = ETIMEDOUT; break;
    case NET_EHOSTUNREACH: *error = EHOSTUNREACH; break;
    case NET_ENETUNREACH: *error = ENETUNREACH; break;
    default: *error = EIO; break;
    }
    return 0;
}

static int wait_socket(int fd, short events)
{
    struct pollfd descriptor = { .fd = fd, .events = events };
    int ready = ps3_poll(&descriptor, 1, SOCKET_TIMEOUT_MS);
    if (ready > 0)
        return 0;
    if (ready == 0)
        errno = ETIMEDOUT;
    return -1;
}

ssize_t ps3_recv(int fd, void *buffer, size_t size, int flags)
{
    if (ps3_stop_requested()) {
        errno = ECANCELED;
        return -1;
    }
    ssize_t result = recv(fd, buffer, size, flags | MSG_DONTWAIT);
    if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
        wait_socket(fd, POLLIN) == 0)
        result = recv(fd, buffer, size, flags | MSG_DONTWAIT);
    return result;
}

ssize_t ps3_send(int fd, const void *buffer, size_t size)
{
    if (ps3_stop_requested()) {
        errno = ECANCELED;
        return -1;
    }
    ssize_t result = send(fd, buffer, size, MSG_DONTWAIT);
    if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) &&
        wait_socket(fd, POLLOUT) == 0)
        result = send(fd, buffer, size, MSG_DONTWAIT);
    return result;
}

bool ps3_parse_ipv4(const char *text, struct in_addr *address)
{
    uint32_t value = 0;
    for (int octet = 0; octet < 4; octet++) {
        unsigned part = 0;
        unsigned digits = 0;
        while (*text >= '0' && *text <= '9') {
            part = part * 10 + (*text++ - '0');
            if (++digits > 3 || part > 255)
                return false;
        }
        if (!digits || *text != (octet == 3 ? '\0' : '.'))
            return false;
        value = (value << 8) | part;
        text++;
    }
    address->s_addr = htonl(value);
    return true;
}

/* The console UI accepts numeric IPv4 addresses. No DNS calls are needed. */
int ps3_getaddrinfo(const char *node, const char *service,
                   const struct addrinfo *hints, struct addrinfo **result)
{
    struct address_result {
        struct addrinfo info;
        struct sockaddr_in address;
    };
    struct sockaddr_in address = { .sin_len = sizeof(address), .sin_family = AF_INET };
    *result = NULL;
    if ((hints->ai_family != AF_INET && hints->ai_family != AF_UNSPEC) ||
        (node && !ps3_parse_ipv4(node, &address.sin_addr)))
        return EINVAL;
    if (service) {
        char *end;
        unsigned long port = strtoul(service, &end, 10);
        if (end == service || *end || port > 65535)
            return EINVAL;
        address.sin_port = htons(port);
    }
    if (!node && !(hints->ai_flags & AI_PASSIVE))
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    struct address_result *entry = calloc(1, sizeof(*entry));
    if (!entry)
        return ENOMEM;
    entry->address = address;
    entry->info.ai_family = AF_INET;
    entry->info.ai_socktype = hints->ai_socktype;
    entry->info.ai_addrlen = sizeof(address);
    entry->info.ai_addr = (struct sockaddr *)&entry->address;
    *result = &entry->info;
    return 0;
}

void ps3_freeaddrinfo(struct addrinfo *result)
{
    free(result);
}

const char *ps3_gai_strerror(int error)
{
    return error == ENOMEM ? "out of memory" : "expected a numeric IPv4 address";
}

const char *ps3_inet_ntop(int family, const void *addr, char *text, socklen_t size)
{
    if (family != AF_INET) {
        errno = EAFNOSUPPORT;
        return NULL;
    }
    const unsigned char *bytes = addr;
    int len = snprintf(text, size, "%u.%u.%u.%u", bytes[0], bytes[1], bytes[2], bytes[3]);
    if (len < 0 || (unsigned)len >= size) {
        errno = ENOSPC;
        return NULL;
    }
    return text;
}

static void thread_main(void *arg)
{
    struct ps3_thread *thread = arg;
    thread->entry(thread->arg);
    sysThreadExit(0);
}

int ps3_thread_create(struct ps3_thread *thread, void *(*entry)(void *),
                      void *arg, const char *name)
{
    thread->entry = entry;
    thread->arg = arg;
    return sysThreadCreate(&thread->id, thread_main, thread, 1001, 128 * 1024,
                           THREAD_JOINABLE, (char *)name);
}

int ps3_thread_join(struct ps3_thread *thread)
{
    uint64_t result;
    return sysThreadJoin(thread->id, &result);
}

int ps3_mutex_init(sys_lwmutex_t *mutex)
{
    const sys_lwmutex_attr_t attr = {
        .attr_protocol = SYS_LWMUTEX_PROTOCOL_PRIO,
        .attr_recursive = SYS_LWMUTEX_ATTR_NOT_RECURSIVE,
        .name = "iperf",
    };
    return sysLwMutexCreate(mutex, &attr);
}
