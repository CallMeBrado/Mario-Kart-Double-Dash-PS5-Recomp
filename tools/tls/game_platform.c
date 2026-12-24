/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mbedtls/entropy.h"
#include "mbedtls/platform_time.h"
#include "random_bytes.h"

int mbedtls_hardware_poll(void *ctx, unsigned char *data, size_t len, size_t *used)
{
    (void)ctx;
    *used = 0;
    size_t n = len < 32 ? len : 32;
    if (!random_bytes(data, n)) return MBEDTLS_ERR_ENTROPY_SOURCE_FAILED;
    *used = n;
    return 0;
}

#ifdef __PROSPERO__
#include <time.h>
mbedtls_ms_time_t mbedtls_ms_time(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts)) return (mbedtls_ms_time_t)time(NULL) * 1000;
    return (mbedtls_ms_time_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#endif
