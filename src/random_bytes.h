/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>

/* Neither diagnostics nor setup should depend on /dev being mounted in a
 * title sandbox. All callers request at most 32 bytes. */
static inline bool random_bytes(void *dst, size_t n)
{
#ifdef __PROSPERO__
    extern int sceRandomGetRandomNumber(void *, size_t);
    if (n<=64 && sceRandomGetRandomNumber(dst,n)==0) return true;
    extern int sysctlbyname(const char *, void *, size_t *, const void *, size_t);
    size_t got = n;
    if (sysctlbyname("kern.arandom", dst, &got, NULL, 0) == 0 && got == n) return true;
#endif
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return false;
    bool ok = read(fd, dst, n) == (ssize_t)n;
    close(fd);
    return ok;
}
