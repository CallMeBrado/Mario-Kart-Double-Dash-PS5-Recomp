/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "setup.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DOL_SIZE = 3572640, FST_ENTRIES = 182 };

static uint32_t be32(const unsigned char *p)
{
    return ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
}

/* This executable revision matches the generated code. The disc layout may
 * differ between a full DVD and a trimmed image. */
static bool valid_dol(FILE *disc, uint32_t offset)
{
    if (fseek(disc, offset, SEEK_SET)) return false;
    uint32_t table[256], crc = 0xffffffffu;
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t t = i;
        for (int j = 0; j < 8; ++j) t = (t >> 1) ^ ((t & 1) ? 0xedb88320u : 0);
        table[i] = t;
    }
    unsigned char chunk[8192];
    for (size_t left = DOL_SIZE; left;) {
        size_t n = left < sizeof chunk ? left : sizeof chunk;
        if (fread(chunk, 1, n, disc) != n) return false;
        for (size_t j = 0; j < n; ++j) crc = table[(crc ^ chunk[j]) & 255] ^ (crc >> 8);
        left -= n;
    }
    return ~crc == 0xb7efaa26u;
}

/* Check all 166 file extents. Merely checking the executable and the
 * table itself would accept a truncated transfer with missing race data. */
static bool valid_table(const unsigned char *fst, uint32_t length, uint32_t size)
{
    if (be32(fst) != 0x01000000 || be32(fst+4) || be32(fst+8) != FST_ENTRIES)
        return false;
    uint32_t parents[FST_ENTRIES] = {0}, ends[FST_ENTRIES] = {FST_ENTRIES};
    unsigned depth = 0, files = 0;
    for (unsigned i = 1; i < FST_ENTRIES; ++i) {
        while (depth && i == ends[depth]) --depth;
        const unsigned char *entry = fst + i*12;
        uint32_t name = 12*FST_ENTRIES + (be32(entry) & 0xffffff);
        uint32_t offset = be32(entry+4), count = be32(entry+8);
        if (name >= length || !fst[name] || !memchr(fst+name, 0, length-name)) return false;
        if (entry[0] == 1) {
            if (offset != parents[depth] || count <= i || count > ends[depth]) return false;
            parents[++depth] = i;
            ends[depth] = count;
        } else {
            if (entry[0] || offset > size || count > size-offset) return false;
            ++files;
        }
    }
    return files == 166;
}

int setup_valid_disc(const char *file)
{
    unsigned char hdr[0x440];
    FILE *disc = fopen(file, "rb");
    if (!disc) return 0;
    bool ok = false;
    if (fread(hdr, 1, sizeof hdr, disc) != sizeof hdr ||
        memcmp(hdr, "GM4E01\0\0", 8) || be32(hdr+28) != 0xc2339f3d ||
        !memchr(hdr+32, 0, 0x400) || fseek(disc, 0, SEEK_END)) goto done;
    long n = ftell(disc);
    if (n < DOL_SIZE || n > SETUP_MAX_ISO) goto done;
    uint32_t size = (uint32_t)n, dol = be32(hdr+0x420), fst = be32(hdr+0x424);
    uint32_t len = be32(hdr+0x428), cap = be32(hdr+0x42c);
    if (dol < 0x2440 || dol > size-DOL_SIZE || fst < 0x2440 || fst > size ||
        len < 12*FST_ENTRIES || len > size-fst || len > cap || cap > 0x100000 ||
        fseek(disc, fst, SEEK_SET)) goto done;
    unsigned char *table = malloc(len);
    if (!table) goto done;
    ok = fread(table, 1, len, disc) == len && valid_table(table, len, size);
    free(table);
    if (ok) ok = valid_dol(disc, dol);
done:
    fclose(disc);
    return ok;
}
