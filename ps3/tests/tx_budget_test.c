#include "../tx_budget.h"
#include <assert.h>
#include <stdint.h>

int main(void)
{
    const unsigned reserve = 128 * 1024;
    const size_t block = 131072;
    assert(ps3_tcp_write_size(0, block) == 0);
    assert(ps3_tcp_write_size(2832, block) == 0);
    assert(ps3_tcp_write_size(reserve, block) == 0);
    assert(ps3_tcp_write_size(reserve + 16383, block) == 0);
    assert(ps3_tcp_write_size(reserve + 16384, block) == 8192);
    assert(ps3_tcp_write_size(reserve + 2, 1) == 1);
    assert(ps3_tcp_write_size(reserve + 2 * block, block) == block);
    assert(ps3_tcp_write_size(UINT32_MAX, 0) == 0);

    /* Replay the decline measured on the DEX. Recheck after each write,
     * including after the ACKs have freed enough space to resume. */
    unsigned samples[] = {379600, 302080, 151368, 5176, 4384, 184000, 400000};
    size_t expected[] = {124264, 85504, 10148, 0, 0, 26464, block};
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
        assert(ps3_tcp_write_size(samples[i], block) == expected[i]);

    for (unsigned free = 0; free <= 1024 * 1024; free += 17) {
        size_t n = ps3_tcp_write_size(free, SIZE_MAX);
        assert(!n || (n >= 8192 && reserve + 2 * n <= free));
    }
    return 0;
}
