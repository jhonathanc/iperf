#ifndef IPERF_PS3_PLATFORM_H
#define IPERF_PS3_PLATFORM_H

#include <stdbool.h>
#include <stdatomic.h>
#include <sys/types.h>
#include <sys/select.h>
#include <unistd.h>
#include <net/net.h>
#include <netdb.h>
#include <sys/thread.h>
#include <lv2/systime.h>
#include <lv2/mutex.h>

/* Space and alignment for socket addresses. The SDK omits this POSIX type. */
struct sockaddr_storage {
    uint8_t ss_len;
    sa_family_t ss_family;
    char padding[118];
    uint64_t alignment;
};

/* libnet tags socket descriptors for Newlib's read/write/close. The fd_set
 * macros in Newlib expect an untagged index, and iperf uses -1 for no socket. */
static inline void ps3_fd_set(int socket, fd_set *set)
{
    if (socket >= 0 && SOCKET_FD(socket) < FD_SETSIZE)
        FD_SET(SOCKET_FD(socket), set);
}

static inline void ps3_fd_clear(int socket, fd_set *set)
{
    if (socket >= 0 && SOCKET_FD(socket) < FD_SETSIZE)
        FD_CLR(SOCKET_FD(socket), set);
}

static inline int ps3_fd_isset(int socket, const fd_set *set)
{
    return socket >= 0 && SOCKET_FD(socket) < FD_SETSIZE &&
           FD_ISSET(SOCKET_FD(socket), set);
}

#undef FD_SET
#undef FD_CLR
#undef FD_ISSET
#define FD_SET(s, fds) ps3_fd_set((s), (fds))
#define FD_CLR(s, fds) ps3_fd_clear((s), (fds))
#define FD_ISSET(s, fds) ps3_fd_isset((s), (fds))

int ps3_socket(int family, int type, int protocol);
int ps3_accept(int socket, struct sockaddr *address, socklen_t *len);
int ps3_bind(int socket, const struct sockaddr *address, socklen_t len);
int ps3_connect(int socket, const struct sockaddr *address, socklen_t len);
int ps3_listen(int socket, int backlog);
int ps3_shutdown(int socket, int mode);
void ps3_cancel_socket(int socket);
void ps3_log_stuck_socket_io(void);
int ps3_close(int fd);
int ps3_setsockopt(int socket, int level, int option, const void *value, socklen_t len);
int ps3_getsockopt(int socket, int level, int option, void *value, socklen_t *len);
enum ps3_socket_role { PS3_SOCKET_UNKNOWN, PS3_SOCKET_CONTROL, PS3_SOCKET_LISTENER, PS3_SOCKET_STREAM };
enum { PS3_ACCEPT_RETRY = -3 };
void ps3_socket_role(int fd, enum ps3_socket_role role);
bool ps3_is_stream_socket(int fd);
void ps3_log_socket_buffers(int fd);
void ps3_log_network_pool(void);
void ps3_log_network_memory(const char *event);
int ps3_select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *errorfds,
               struct timeval *timeout);
int ps3_poll(struct pollfd *fds, nfds_t count, int timeout);
int ps3_connect_error(int socket, int *error);
ssize_t ps3_recv(int socket, void *buffer, size_t size, int flags);
ssize_t ps3_send(int socket, const void *buffer, size_t size, bool tcp);

int ps3_getaddrinfo(const char *node, const char *service,
                   const struct addrinfo *hints, struct addrinfo **result);
void ps3_freeaddrinfo(struct addrinfo *result);
const char *ps3_gai_strerror(int error);
const char *ps3_inet_ntop(int family, const void *addr, char *text, socklen_t size);
bool ps3_parse_ipv4(const char *text, struct in_addr *address);

void ps3_set_stop(bool stop);
bool ps3_stop_requested(void);

struct ps3_thread {
    sys_ppu_thread_t id;
    void *(*entry)(void *);
    void *arg;
    const char *name;
    unsigned context_slot;
    atomic_bool finished;
};

int ps3_thread_create(struct ps3_thread *thread, void *(*entry)(void *),
                      void *arg, const char *name);
int ps3_thread_join(struct ps3_thread *thread);
int ps3_mutex_init(sys_lwmutex_t *mutex);

#define socket(family, type, protocol) ps3_socket(family, type, protocol)
#define bind ps3_bind
#define connect ps3_connect
#define listen ps3_listen
#define shutdown ps3_shutdown
#define close ps3_close
#define setsockopt ps3_setsockopt
#define getsockopt ps3_getsockopt
#define select ps3_select
#define poll(fds, count, timeout) ps3_poll(fds, count, timeout)
#define getaddrinfo ps3_getaddrinfo
#define freeaddrinfo ps3_freeaddrinfo
#define gai_strerror ps3_gai_strerror
#define inet_ntop ps3_inet_ntop

#endif
