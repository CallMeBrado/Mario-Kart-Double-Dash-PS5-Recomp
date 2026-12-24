/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __PROSPERO__
#include <cpuid.h>
#include <immintrin.h>
#include <string.h>
#endif

/* Neither diagnostics nor setup should depend on /dev being mounted in a
 * title sandbox. All callers request at most 32 bytes. */
static inline bool random_bytes(void *dst, size_t n)
{
#ifdef __PROSPERO__
    extern int sysctlbyname(const char *, void *, size_t *, const void *, size_t);
    size_t got = n;
    if (sysctlbyname("kern.arandom", dst, &got, NULL, 0) == 0 && got == n) return true;
    // A sandbox can lack both the BSD random sysctl and a /dev mount.
    // No extra system module is required on CPUs exposing RDRAND.
    unsigned a,b,c,d;
    if (__get_cpuid(1,&a,&b,&c,&d) && (c & (1u<<30))) {
        size_t pos=0;
        while (pos<n) {
            unsigned long long word;
            int tries=10;
            while (tries>0 && !_rdrand64_step(&word)) --tries;
            if (!tries) break;
            size_t len=n-pos<sizeof word ? n-pos : sizeof word;
            memcpy((unsigned char *)dst+pos,&word,len);
            pos+=len;
        }
        if (pos==n) return true;
    }
#endif
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return false;
    bool ok = read(fd, dst, n) == (ssize_t)n;
    close(fd);
    return ok;
}
