/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Adapted from CallMeBrado/Pokopia-PS5-Recomp gfx-bridge/telemetry.c.
 * The title's libc does not supply getaddrinfo. One IN/A question and a
 * bounded, non-recursive reply parser suffice for the collector. */
#ifndef MKDD_REPORT_DNS_H
#define MKDD_REPORT_DNS_H

#include <stdint.h>
#include <string.h>

/* The endpoint parser already enforces label and host bounds. */
static inline size_t report_dns_query(uint8_t out[512], const char *host, uint16_t id)
{
    memset(out, 0, 12);
    out[0] = (uint8_t)(id >> 8);
    out[1] = (uint8_t)id;
    out[2] = 1; /* recursion desired */
    out[5] = 1;
    size_t n = 12;
    while (*host) {
        size_t len = strcspn(host, ".");
        if (!len || len > 63 || n + len + 6 > 512) return 0;
        out[n++] = (uint8_t)len;
        memcpy(out + n, host, len);
        n += len;
        host += len;
        if (*host == '.') ++host;
    }
    memcpy(out + n, "\x00\x00\x01\x00\x01", 5);
    return n + 5;
}

static inline uint32_t report_dns_answer(const uint8_t *query, size_t qlen,
                                         const uint8_t *p, size_t n)
{
    if (qlen < 17 || n < qlen || memcmp(query, p, 2) ||
        (p[2] & 0xfa) != 0x80 || (p[3] & 15) || p[4] || p[5] != 1 ||
        memcmp(query + 12, p + 12, qlen - 12)) return 0;
    unsigned answers = p[6] * 256u + p[7];
    size_t i = qlen;
    while (answers--) {
        for (;;) {
            if (i >= n) return 0;
            uint8_t len = p[i++];
            if (!len) break;
            if ((len & 0xc0) == 0xc0) {
                ++i; /* compressed pointer, never followed */
                break;
            }
            if (len > 63) return 0;
            i += len;
        }
        if (i + 10 > n) return 0;
        size_t len = p[i + 8] * 256u + p[i + 9];
        if (i + 10 + len > n) return 0;
        if (len == 4 && !memcmp(p + i, "\x00\x01\x00\x01", 4)) {
            uint32_t addr;
            memcpy(&addr, p + i + 10, 4);
            return addr;
        }
        i += 10 + len;
    }
    return 0;
}

#endif
