/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "../random_bytes.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* One installation has a single writer. Never rotate either half of an
 * existing identity, even after a malformed or unreadable file. */
static inline bool report_identity(const char *path, uint8_t tokens[32])
{
    FILE *f = fopen(path, "rb");
    if (f) {
        bool ok = fread(tokens, 1, 32, f) == 32 && fgetc(f) == EOF && !ferror(f);
        return fclose(f) == 0 && ok;
    }
    if (errno != ENOENT || !random_bytes(tokens, 32)) return false;
    char temp[512];
    int n = snprintf(temp, sizeof temp, "%s.tmp", path);
    if (n < 0 || n >= (int)sizeof temp) return false;
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    bool ok = write(fd, tokens, 32) == 32 && fsync(fd) == 0;
    if (close(fd) != 0 || !ok || rename(temp, path) != 0) {
        remove(temp);
        return false;
    }
    return true;
}
