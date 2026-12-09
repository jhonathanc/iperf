#ifndef IPERF_PS3_TX_BUDGET_H
#define IPERF_PS3_TX_BUDGET_H

#include <stddef.h>

/* GameOS shares the kernel network arena with the driver, control traffic
 * and other sockets. Leave the SDK's suggested headroom and allow for
 * packet metadata, rounding and allocations between the sample and send.
 * This is an estimate, not a reservation made by the kernel. */
static inline size_t ps3_tcp_write_size(unsigned available, size_t requested)
{
    const unsigned reserve = 128u * 1024;
    if (available <= reserve)
        return 0;
    size_t payload = (available - reserve) / 2;
    if (payload >= requested)
        return requested;
    /* Avoid a stream of tiny allocations when the queues are full. */
    return payload >= 8192 ? payload : 0;
}

#endif
