#include "platform.h"
#include "log.h"
#include "tx_budget.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <lv2/systime.h>
#include <lv2/thread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reent.h>
#include <unistd.h>

/* Call the SDK functions from this translation unit. */
#undef accept
#undef poll
#undef socket
#undef bind
#undef connect
#undef listen
#undef shutdown
#undef close
#undef setsockopt
#undef getsockopt

enum { STOP_POLL_MS = 50, SOCKET_TIMEOUT_MS = 5000 };

static atomic_bool stop_requested;
static atomic_uint active_threads;
static _Atomic unsigned char socket_roles[FD_SETSIZE];
static atomic_bool socket_stopping[FD_SETSIZE];
enum { IO_IDLE, IO_SEND, IO_RECV, IO_POLL, IO_NET_SEND };
static _Atomic unsigned char socket_io_phase[FD_SETSIZE];
static _Atomic int64_t socket_stop_time[FD_SETSIZE];
#ifdef PS3_TRACE_NET_SEND
static atomic_uint socket_send_size[FD_SETSIZE];
static atomic_uint socket_send_flags[FD_SETSIZE];
#endif
extern int closesocket(int fd);
static netInitParam network_pool;
static int network_pool_result;
static bool network_pool_seen;

/* PSL1GHT exports sys_net_if_ctl as netIfCtl without a public prototype. */
extern s32 netIfCtl(s32 interface_id, s32 command, void *value, s32 length);
enum { KERNEL_FREE = 0x280, KERNEL_MIN = 0x281, LIB_FREE = 0x282, LIB_MIN = 0x283 };
static sys_lwmutex_t tcp_writer;
static atomic_uint memory_waits, partial_grants;
static atomic_uint lowest_sample = UINT_MAX;

static int free_bytes(int command)
{
    unsigned bytes = 0;
    if (netIfCtl(0, command, &bytes, sizeof(bytes)) < 0 || bytes > INT_MAX)
        return -1;
    return (int)bytes;
}

void ps3_log_network_memory(const char *event)
{
    if (!network_pool_seen || network_pool_result || !ps3_log_enabled(PS3_LOG_DEBUG))
        return;
    int saved = errno;
    int kernel = free_bytes(KERNEL_FREE), minimum = free_bytes(KERNEL_MIN);
    int lib = free_bytes(LIB_FREE), lib_minimum = free_bytes(LIB_MIN);
    unsigned low = atomic_exchange(&lowest_sample, UINT_MAX);
    ps3_log(PS3_LOG_DEBUG, "net memory %s kernel_free=%d kernel_min=%d lib_free=%d lib_min=%d sample_min=%d waits=%u partial=%u",
            event, kernel, minimum, lib, lib_minimum, low == UINT_MAX ? -1 : (int)low,
            atomic_exchange(&memory_waits, 0), atomic_exchange(&partial_grants, 0));
    errno = saved;
}

/* The SDK libc's __getreent() returns _impure_ptr for every PPU thread.
 * Keep Newlib's errno and scratch state private to our worker threads. */
static struct {
    atomic_bool reserved;
    _Atomic sys_ppu_thread_t owner;
    struct _reent *context;
} worker_contexts[32];
static atomic_uint registered_contexts;

struct _reent *__real___getreent(void);

struct _reent *__wrap___getreent(void)
{
    sys_ppu_thread_t id;
    if (atomic_load(&registered_contexts) && sysThreadGetId(&id) == 0) {
        for (size_t i = 0; i < sizeof(worker_contexts) / sizeof(worker_contexts[0]); i++)
            if (atomic_load(&worker_contexts[i].owner) == id)
                return worker_contexts[i].context;
    }
    return __real___getreent();
}

static bool tracks_socket(int fd)
{
    return fd >= 0 && (fd & SOCKET_FD_MASK) && SOCKET_FD(fd) < FD_SETSIZE;
}

static atomic_bool *socket_stop_flag(int fd)
{
    return tracks_socket(fd) ? &socket_stopping[SOCKET_FD(fd)] : NULL;
}

static bool io_stop_requested(const atomic_bool *flag)
{
    return ps3_stop_requested() ||
           (flag && atomic_load_explicit(flag, memory_order_relaxed));
}

static _Atomic unsigned char *trace_socket_io(int fd)
{
    return ps3_log_enabled(PS3_LOG_TRACE) && tracks_socket(fd) ?
        &socket_io_phase[SOCKET_FD(fd)] : NULL;
}

#ifdef PS3_TRACE_NET_SEND
ssize_t __real_netSend(s32 fd, const void *buffer, size_t size, s32 flags);

ssize_t __wrap_netSend(s32 fd, const void *buffer, size_t size, s32 flags)
{
    if (fd < 0 || fd >= FD_SETSIZE || !ps3_log_enabled(PS3_LOG_TRACE))
        return __real_netSend(fd, buffer, size, flags);

    unsigned char previous = atomic_load_explicit(&socket_io_phase[fd], memory_order_relaxed);
    atomic_store_explicit(&socket_send_size[fd], size, memory_order_relaxed);
    atomic_store_explicit(&socket_send_flags[fd], flags, memory_order_relaxed);
    atomic_store_explicit(&socket_io_phase[fd], IO_NET_SEND, memory_order_release);
    ssize_t result = __real_netSend(fd, buffer, size, flags);
    atomic_store_explicit(&socket_io_phase[fd], previous, memory_order_release);
    return result;
}
#endif

static enum ps3_socket_role get_role(int fd)
{
    return tracks_socket(fd) ? atomic_load(&socket_roles[SOCKET_FD(fd)]) : PS3_SOCKET_UNKNOWN;
}

static const char *role_name(int fd)
{
    static const char *const names[] = { "unknown", "control", "listener", "stream" };
    return names[get_role(fd)];
}

void ps3_socket_role(int fd, enum ps3_socket_role role)
{
    if (tracks_socket(fd))
        atomic_store(&socket_roles[SOCKET_FD(fd)], role);
    ps3_log(PS3_LOG_DEBUG, "socket role=%s fd=%d raw=%d", role_name(fd), fd, SOCKET_FD(fd));
}

bool ps3_is_stream_socket(int fd)
{
    return get_role(fd) == PS3_SOCKET_STREAM;
}

static int native_error(int rc, int error)
{
    /* libnet uses ENOSYS as its own guard when the module is uninitialized. */
    return rc < 0 && error != ENOSYS ? net_errno : -1;
}

static void socket_event(const char *operation, int fd, int rc, int error, int native)
{
    enum ps3_log_level level = rc < 0 ? PS3_LOG_INFO : PS3_LOG_DEBUG;
    if (ps3_log_enabled(level))
        ps3_log(level, "%s role=%s fd=%d raw=%d rc=%d errno=%d (%s) gameos=%d",
                operation, role_name(fd), fd, fd < 0 ? -1 : SOCKET_FD(fd),
                rc, error, error ? strerror(error) : "-", native);
}

static int report_socket(const char *operation, int fd, int rc, int saved)
{
    int error = rc < 0 ? saved : 0;
    int native = native_error(rc, saved);
    socket_event(operation, fd, rc, error, native);
    errno = saved;
    return rc;
}

s32 __real_netInitializeNetworkEx(netInitParam *param);

s32 __wrap_netInitializeNetworkEx(netInitParam *param)
{
    const sys_lwmutex_attr_t attr = {
        .attr_protocol = SYS_LWMUTEX_PROTOCOL_FIFO,
        .attr_recursive = SYS_LWMUTEX_ATTR_NOT_RECURSIVE,
        .name = "tcp_tx",
    };
    network_pool = *param;
    network_pool_seen = true;
    network_pool_result = sysLwMutexCreate(&tcp_writer, &attr);
    if (network_pool_result)
        return network_pool_result;
    network_pool_result = __real_netInitializeNetworkEx(param);
    if (network_pool_result)
        sysLwMutexDestroy(&tcp_writer);
    return network_pool_result;
}

void ps3_log_network_pool(void)
{
    if (!network_pool_seen)
        return;
    u32 alignment = network_pool.memory & (0u - network_pool.memory);
    ps3_log(PS3_LOG_INFO, "netInitializeNetworkEx rc=0x%08x pool_bytes=%u address=0x%08x alignment=%u flags=0x%x",
            (unsigned)network_pool_result, network_pool.memory_size, network_pool.memory, alignment,
            (unsigned)network_pool.flags);
    ps3_log_network_memory("init");
}

s32 __real_netFinalizeNetwork(void);

s32 __wrap_netFinalizeNetwork(void)
{
    s32 result = __real_netFinalizeNetwork();
    if (network_pool_seen && !network_pool_result)
        sysLwMutexDestroy(&tcp_writer);
    ps3_log(PS3_LOG_INFO, "netFinalizeNetwork rc=0x%08x", (unsigned)result);
    return result;
}

void ps3_set_stop(bool stop)
{
    atomic_store(&stop_requested, stop);
    if (stop)
        ps3_log(PS3_LOG_DEBUG, "stop requested active_threads=%u", atomic_load(&active_threads));
}

bool ps3_stop_requested(void)
{
    return atomic_load_explicit(&stop_requested, memory_order_relaxed);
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
    int result = socket(family, type, protocol);
    int saved = errno;
    atomic_bool *stop = socket_stop_flag(result);
    if (stop)
        atomic_store_explicit(stop, false, memory_order_relaxed);
    report_socket("socket", result, result, saved);
    return check_socket(result);
}

int ps3_accept(int fd, struct sockaddr *address, socklen_t *len)
{
    int result = accept(fd, address, len);
    int saved = errno;
    atomic_bool *stop = socket_stop_flag(result);
    if (stop)
        atomic_store_explicit(stop, false, memory_order_relaxed);
    report_socket("accept", fd, result, saved);
    return check_socket(result);
}

int ps3_bind(int fd, const struct sockaddr *address, socklen_t len)
{
    int result = bind(fd, address, len);
    return report_socket("bind", fd, result, errno);
}

int ps3_connect(int fd, const struct sockaddr *address, socklen_t len)
{
    int result = connect(fd, address, len);
    int saved = errno;
    if (result >= 0 || (saved != EINPROGRESS && saved != EWOULDBLOCK))
        return report_socket("connect", fd, result, saved);
    ps3_log(PS3_LOG_DEBUG, "connect pending fd=%d raw=%d errno=%d gameos=%d",
            fd, SOCKET_FD(fd), saved, native_error(result, saved));
    errno = saved;
    return result;
}

int ps3_listen(int fd, int backlog)
{
    int result = listen(fd, backlog);
    return report_socket("listen", fd, result, errno);
}

int ps3_shutdown(int fd, int mode)
{
    int result = shutdown(fd, mode);
    return report_socket("shutdown", fd, result, errno);
}

void ps3_cancel_socket(int fd)
{
    atomic_bool *stop = socket_stop_flag(fd);
    if (stop) {
        if (ps3_log_enabled(PS3_LOG_TRACE))
            atomic_store(&socket_stop_time[SOCKET_FD(fd)], sysGetSystemTime());
        atomic_store_explicit(stop, true, memory_order_relaxed);
    }
    ps3_log(PS3_LOG_DEBUG, "stream stop requested fd=%d", fd);
    ps3_shutdown(fd, SHUT_RDWR);
}

void ps3_log_stuck_socket_io(void)
{
    if (!ps3_log_enabled(PS3_LOG_TRACE))
        return;
    const int64_t now = sysGetSystemTime();
    static const char *const phases[] = { "idle", "send", "recv", "poll", "netSend" };
    for (int fd = 0; fd < FD_SETSIZE; fd++) {
        int64_t stopped = atomic_load(&socket_stop_time[fd]);
        if (!stopped || now - stopped < 1000000 ||
            !atomic_compare_exchange_strong(&socket_stop_time[fd], &stopped, 0))
            continue;
        unsigned phase = atomic_load_explicit(&socket_io_phase[fd], memory_order_acquire);
#ifdef PS3_TRACE_NET_SEND
        if (phase == IO_NET_SEND) {
            ps3_log(PS3_LOG_INFO, "socket still inside native netSend raw=%d bytes=%u flags=0x%02x after cancel +%lldms",
                    fd, atomic_load_explicit(&socket_send_size[fd], memory_order_relaxed),
                    atomic_load_explicit(&socket_send_flags[fd], memory_order_relaxed),
                    (long long)(now - stopped) / 1000);
            continue;
        }
#endif
        if (phase != IO_IDLE)
            ps3_log(PS3_LOG_INFO, "socket still inside native %s raw=%d after cancel +%lldms",
                    phases[phase], fd, (long long)(now - stopped) / 1000);
    }
}

int ps3_close(int fd)
{
    if (fd < 0 || !(fd & SOCKET_FD_MASK))
        return close(fd);

    /* Clear the metadata before the SDK can hand this descriptor out again. */
    const char *role = role_name(fd);
    if (ps3_is_stream_socket(fd))
        ps3_log_network_memory("close");
    if (tracks_socket(fd)) {
        atomic_store(&socket_stop_time[SOCKET_FD(fd)], 0);
        atomic_store(&socket_roles[SOCKET_FD(fd)], PS3_SOCKET_UNKNOWN);
    }
    int result = closesocket(fd);
    int saved = errno;
    int native = native_error(result, saved);
    ps3_log(result < 0 ? PS3_LOG_INFO : PS3_LOG_DEBUG,
            "close role=%s fd=%d raw=%d rc=%d errno=%d gameos=%d",
            role, fd, SOCKET_FD(fd), result, result < 0 ? saved : 0, native);
    errno = saved;
    return result;
}

int ps3_getsockopt(int fd, int level, int option, void *value, socklen_t *len)
{
    int result = getsockopt(fd, level, option, value, len);
    int saved = errno;
    if (result < 0)
        ps3_log(PS3_LOG_INFO, "getsockopt level=0x%x option=0x%x", level, option);
    return report_socket("getsockopt", fd, result, saved);
}

int ps3_setsockopt(int fd, int level, int option, const void *value, socklen_t len)
{
    int result = setsockopt(fd, level, option, value, len);
    int saved = errno;
    int native = native_error(result, saved);
    if (level == SOL_SOCKET && (option == SO_SNDBUF || option == SO_RCVBUF) &&
        len == sizeof(int) && ps3_log_enabled(result < 0 ? PS3_LOG_INFO : PS3_LOG_DEBUG)) {
        int effective = 0;
        socklen_t size = sizeof(effective);
        int status = getsockopt(fd, level, option, &effective, &size);
        int read_error = status < 0 ? errno : 0;
        int read_native = native_error(status, read_error);
        int requested;
        memcpy(&requested, value, sizeof(requested));
        ps3_log(result < 0 ? PS3_LOG_INFO : PS3_LOG_DEBUG,
                "%s role=%s fd=%d raw=%d requested=%d set_rc=%d errno=%d (%s) gameos=%d read_rc=%d read_errno=%d read_gameos=%d effective=%d delta=%lld",
                option == SO_SNDBUF ? "SO_SNDBUF" : "SO_RCVBUF", role_name(fd), fd,
                SOCKET_FD(fd), requested, result, result < 0 ? saved : 0,
                result < 0 ? strerror(saved) : "-", native, status, read_error, read_native,
                status < 0 ? -1 : effective, status < 0 ? 0 : (long long)effective - requested);
    } else if (result < 0) {
        ps3_log(PS3_LOG_INFO, "setsockopt level=0x%x option=0x%x", level, option);
    }
    socket_event("setsockopt", fd, result, result < 0 ? saved : 0, native);
    errno = saved;
    return result;
}

void ps3_log_socket_buffers(int fd)
{
    if (!ps3_log_enabled(PS3_LOG_DEBUG))
        return;
    int saved = errno;
    int send_size = -1, recv_size = -1;
    socklen_t size = sizeof(int);
    ps3_getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &send_size, &size);
    size = sizeof(int);
    ps3_getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &recv_size, &size);
    ps3_log(PS3_LOG_DEBUG, "effective buffers role=%s fd=%d raw=%d send=%d recv=%d",
            role_name(fd), fd, SOCKET_FD(fd), send_size, recv_size);
    ps3_log_network_memory("socket");
    errno = saved;
}

static int poll_sockets(struct pollfd *fds, nfds_t count, int timeout, const atomic_bool *stop)
{
    const int64_t deadline = timeout < 0 ? INT64_MAX :
                             sysGetSystemTime() + (int64_t)timeout * 1000;
    unsigned buffer_retries = 0;
    _Atomic unsigned char *phase = stop && count == 1 ? trace_socket_io(fds[0].fd) : NULL;

    do {
        if (io_stop_requested(stop)) {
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

        int ready = 0;
        if (count) {
            if (phase)
                atomic_store_explicit(phase, IO_POLL, memory_order_relaxed);
            ready = poll(fds, count, wait_ms);
            if (phase)
                atomic_store_explicit(phase, IO_IDLE, memory_order_relaxed);
        } else if (wait_ms)
            usleep(wait_ms * 1000);
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0) {
            int saved = errno;
            int native = native_error(ready, saved);
            if (saved == ENOBUFS && !buffer_retries)
                ps3_log_network_memory("poll-ENOBUFS");
            if (saved == ENOBUFS && buffer_retries < 3 &&
                deadline - sysGetSystemTime() > 10000) {
                ++buffer_retries;
                ps3_log(PS3_LOG_TRACE, "poll retry=%u descriptors=%u errno=%d gameos=%d",
                        buffer_retries, (unsigned)count, saved, native);
                usleep(10000);
                continue;
            }
            ps3_log(PS3_LOG_INFO,
                    "poll rc=%d descriptors=%u timeout_ms=%d retries=%u errno=%d (%s) gameos=%d",
                    ready, (unsigned)count, timeout, buffer_retries, saved, strerror(saved), native);
            errno = saved;
            return ready;
        }
        if (ready > 0)
            return ready;
    } while (sysGetSystemTime() < deadline);

    return 0;
}

int ps3_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    return poll_sockets(fds, count, timeout, NULL);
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
            socket_event("poll POLLNVAL", item->fd, -1, EBADF, -1);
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
        return report_socket("getsockopt SO_ERROR", fd, -1, errno);
    /* SO_ERROR uses the GameOS error namespace. */
    int native = *error;
    switch (*error) {
    case 0: break;
    case NET_ECONNREFUSED: *error = ECONNREFUSED; break;
    case NET_ETIMEDOUT: *error = ETIMEDOUT; break;
    case NET_EHOSTUNREACH: *error = EHOSTUNREACH; break;
    case NET_ENETUNREACH: *error = ENETUNREACH; break;
    case NET_ENETDOWN: *error = ENETDOWN; break;
    case NET_ECONNRESET: *error = ECONNRESET; break;
    case NET_ENOBUFS: *error = ENOBUFS; break;
    default: *error = EIO; break;
    }
    socket_event("getsockopt SO_ERROR", fd, native ? -1 : 0, *error, native);
    return 0;
}

static int wait_socket(int fd, short events, int64_t deadline, const atomic_bool *stop)
{
    struct pollfd descriptor = { .fd = fd, .events = events };
    int64_t remaining = deadline - sysGetSystemTime();
    int ready = remaining > 0 ? poll_sockets(&descriptor, 1, (remaining + 999) / 1000, stop) : 0;
    if (ready > 0) {
        if (!(descriptor.revents & POLLNVAL))
            return 0;
        errno = EBADF;
    }
    if (ready == 0)
        errno = ETIMEDOUT;
    return -1;
}

/* The next sender samples only after the preceding nonblocking send has
 * charged its queue. FIFO also gives small or slow flows a turn. Never
 * hold this lock across socket poll, shutdown, control traffic or joins. */
static bool tcp_write(int fd, const void *buffer, size_t size, const atomic_bool *stop,
                      int64_t deadline, _Atomic unsigned char *phase, ssize_t *result)
{
    int64_t remaining = deadline - sysGetSystemTime();
    if (remaining <= 0) {
        errno = ETIMEDOUT;
        return false;
    }
    int rc = sysLwMutexLock(&tcp_writer, remaining);
    if (rc) {
        ps3_log(PS3_LOG_INFO, "TCP writer lock fd=%d rc=0x%08x", fd, (unsigned)rc);
        errno = sysGetSystemTime() >= deadline ? ETIMEDOUT : EIO;
        return false;
    }
    int error = ECANCELED;
    while (!io_stop_requested(stop)) {
        if (sysGetSystemTime() >= deadline) {
            error = ETIMEDOUT;
            break;
        }
        int available = free_bytes(KERNEL_FREE);
        if (available < 0) {
            int native = net_errno;
            sysLwMutexUnlock(&tcp_writer);
            ps3_log(PS3_LOG_INFO, "kernel network memory unavailable fd=%d gameos=%d", fd, native);
            errno = EIO;
            return false;
        }
        unsigned low = atomic_load(&lowest_sample);
        while ((unsigned)available < low &&
               !atomic_compare_exchange_weak(&lowest_sample, &low, (unsigned)available)) {}
        size_t length = ps3_tcp_write_size((unsigned)available, size);
        if (!length) {
            atomic_fetch_add(&memory_waits, 1);
            usleep(250);
            continue;
        }
        if (length < size)
            atomic_fetch_add(&partial_grants, 1);
        if (phase)
            atomic_store_explicit(phase, IO_SEND, memory_order_relaxed);
        *result = send(fd, buffer, length, MSG_DONTWAIT);
        error = errno;
        sysLwMutexUnlock(&tcp_writer);
        errno = error;
        return true;
    }
    sysLwMutexUnlock(&tcp_writer);
    errno = error;
    return false;
}

static ssize_t socket_io(int fd, void *buffer, const void *send_buffer, size_t size, int flags,
                         bool tcp_data)
{
    const char *operation = send_buffer ? "send" : "recv";
    const atomic_bool *stop = socket_stop_flag(fd);
    _Atomic unsigned char *phase = trace_socket_io(fd);
    int64_t deadline = 0;
    while (!io_stop_requested(stop)) {
        ssize_t result;
        if (tcp_data && size) {
            if (!deadline)
                deadline = sysGetSystemTime() + SOCKET_TIMEOUT_MS * 1000LL;
            /* Only syscall errors have a GameOS socket errno and qualify
             * for the normal retry path below. */
            if (!tcp_write(fd, send_buffer, size, stop, deadline, phase, &result)) {
                int saved = errno;
                if (saved != ECANCELED)
                    socket_event("TCP send admission", fd, -1, saved, -1);
                errno = saved;
                return -1;
            }
        } else {
            if (phase)
                atomic_store_explicit(phase, send_buffer ? IO_SEND : IO_RECV, memory_order_relaxed);
            result = send_buffer ? send(fd, send_buffer, size, MSG_DONTWAIT) :
                                   recv(fd, buffer, size, flags | MSG_DONTWAIT);
        }
        if (phase)
            atomic_store_explicit(phase, IO_IDLE, memory_order_relaxed);
        if (result >= 0)
            return result;
        int error = errno;
        if (error != EAGAIN && error != EWOULDBLOCK && error != EINTR && error != ENOBUFS) {
            socket_event(operation, fd, -1, error, native_error(-1, error));
            errno = error;
            return -1;
        }
        if (!deadline)
            deadline = sysGetSystemTime() + SOCKET_TIMEOUT_MS * 1000LL;
        if (error == ENOBUFS) {
            ps3_log(PS3_LOG_TRACE, "%s backpressure fd=%d errno=%d gameos=%d",
                    operation, fd, error, native_error(-1, error));
            ps3_log_network_memory("ENOBUFS");
            usleep(1000);
        }
        if (wait_socket(fd, send_buffer ? POLLOUT : POLLIN, deadline, stop) < 0) {
            int saved = errno;
            if (saved != ECANCELED)
                socket_event(operation, fd, -1, saved, -1);
            errno = saved;
            return -1;
        }
    }
    errno = ECANCELED;
    return -1;
}

ssize_t ps3_recv(int fd, void *buffer, size_t size, int flags)
{
    return socket_io(fd, buffer, NULL, size, flags, false);
}

ssize_t ps3_send(int fd, const void *buffer, size_t size, bool tcp)
{
    return socket_io(fd, NULL, buffer, size, 0, tcp && ps3_is_stream_socket(fd));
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
    unsigned slot = thread->context_slot;
    struct _reent context;
    sys_ppu_thread_t id;
    bool registered = sysThreadGetId(&id) == 0;
    if (registered) {
        _REENT_INIT_PTR(&context);
        worker_contexts[slot].context = &context;
        atomic_store(&worker_contexts[slot].owner, id);
        atomic_fetch_add(&registered_contexts, 1);
    } else {
        ps3_log(PS3_LOG_INFO, "sysThreadGetId failed for %s", thread->name);
    }
    unsigned active = atomic_fetch_add(&active_threads, 1) + 1;
    ps3_log(PS3_LOG_DEBUG, "thread entry name=%s active=%u", thread->name, active);
    thread->entry(thread->arg);
    active = atomic_fetch_sub(&active_threads, 1) - 1;
    ps3_log(PS3_LOG_DEBUG, "thread exit name=%s active=%u", thread->name, active);
    if (registered) {
        _reclaim_reent(&context);
        atomic_store(&worker_contexts[slot].owner, 0);
        atomic_fetch_sub(&registered_contexts, 1);
    }
    atomic_store(&worker_contexts[slot].reserved, false);
    atomic_store(&thread->finished, true);
    sysThreadExit(0);
}

int ps3_thread_create(struct ps3_thread *thread, void *(*entry)(void *),
                      void *arg, const char *name)
{
    thread->entry = entry;
    thread->arg = arg;
    thread->name = name;
    atomic_init(&thread->finished, false);
    unsigned slot;
    for (slot = 0; slot < sizeof(worker_contexts) / sizeof(worker_contexts[0]); slot++) {
        bool expected = false;
        if (atomic_compare_exchange_strong(&worker_contexts[slot].reserved, &expected, true))
            break;
    }
    if (slot == sizeof(worker_contexts) / sizeof(worker_contexts[0])) {
        ps3_log(PS3_LOG_INFO, "no free worker contexts name=%s", name);
        return EAGAIN;
    }
    thread->context_slot = slot;
    const unsigned stack_size = 128 * 1024;
    int result = sysThreadCreate(&thread->id, thread_main, thread, 1001, stack_size,
                                 THREAD_JOINABLE, (char *)name);
    if (result)
        atomic_store(&worker_contexts[slot].reserved, false);
    ps3_log(result ? PS3_LOG_INFO : PS3_LOG_DEBUG,
            "sysThreadCreate name=%s id=%llu stack=%u rc=0x%08x active=%u",
            name, result ? 0 : (unsigned long long)thread->id, stack_size, (unsigned)result,
            atomic_load(&active_threads));
    return result;
}

int ps3_thread_join(struct ps3_thread *thread)
{
    uint64_t result;
    ps3_log(PS3_LOG_DEBUG, "sysThreadJoin requested name=%s id=%llu",
            thread->name, (unsigned long long)thread->id);
    int rc = sysThreadJoin(thread->id, &result);
    ps3_log(rc ? PS3_LOG_INFO : PS3_LOG_DEBUG,
            "sysThreadJoin name=%s id=%llu rc=0x%08x active=%u",
            thread->name, (unsigned long long)thread->id, (unsigned)rc, atomic_load(&active_threads));
    /* A failed join is not evidence that the worker has stopped using its stream. */
    if (rc) {
        while (!atomic_load(&thread->finished))
            usleep(1000);
    }
    return rc;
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
