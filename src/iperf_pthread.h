#include <iperf_config.h>

#if defined(IPERF_PS3)

#define pthread_mutex_lock(m) sysLwMutexLock((m), 0)
#define pthread_mutex_unlock sysLwMutexUnlock
#define pthread_mutex_destroy sysLwMutexDestroy
#define iperf_stream_join(sp) ps3_thread_join(&(sp)->thr)

/* sp->done is set before cancellation. Wake a worker blocked in I/O
 * without terminating it while it owns resources. */
static inline int
iperf_ps3_cancel_stream(int socket)
{
    shutdown(socket, SHUT_RDWR);
    return 0;
}
#define iperf_stream_cancel(sp) iperf_ps3_cancel_stream((sp)->socket)

#elif defined(HAVE_PTHREAD)

#include <pthread.h>
#define iperf_stream_cancel(sp) pthread_cancel((sp)->thr)
#define iperf_stream_join(sp) pthread_join((sp)->thr, NULL)

#if defined(__ANDROID__)

/* Adding missing `pthread` related definitions in Android.
 */

 enum
 {
   PTHREAD_CANCEL_ENABLE,
 #define PTHREAD_CANCEL_ENABLE   PTHREAD_CANCEL_ENABLE
   PTHREAD_CANCEL_DISABLE
 #define PTHREAD_CANCEL_DISABLE  PTHREAD_CANCEL_DISABLE
 };
 enum
 {
   PTHREAD_CANCEL_DEFERRED,
 #define PTHREAD_CANCEL_DEFERRED	PTHREAD_CANCEL_DEFERRED
   PTHREAD_CANCEL_ASYNCHRONOUS
 #define PTHREAD_CANCEL_ASYNCHRONOUS	PTHREAD_CANCEL_ASYNCHRONOUS
 };

int pthread_setcanceltype(int type, int *oldtype);
int pthread_setcancelstate(int state, int *oldstate);
int pthread_cancel(pthread_t thread_id);

#endif // defined(__ANDROID__)

#endif // defined(HAVE_PTHREAD)
