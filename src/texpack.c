/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Random access to ordinary ZIP32 Dolphin texture packs. Never extract paths.
 * All file offsets and sizes come from a bounded central directory. */
#include "texpack.h"
#include "zip_visit.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int stbi_zlib_decode_noheader_buffer(char *, int, const char *, int);

enum { MAX_FILES = 32768, MAX_DIRECTORY = 16 << 20, MAX_FILE = 64 << 20,
       MAX_PATH_BYTES = 1024, MAX_AXIS = 8192, MAX_PIXELS = 4096 * 4096 };

typedef struct {
    char stem[72];
    uint32_t offset, compressed, size, crc, name_crc;
    uint16_t flags, method, name_length;
    uint8_t priority, dds, group, mip;
} Entry;

struct TexPack {
    FILE *file;
    uint32_t end; /* Start of central directory */
    uint32_t crc_table[4][256];
    unsigned count, bases;
    Entry entries[];
};

static uint16_t le16(const unsigned char *p)
{
    return p[0] | (p[1] << 8);
}

static uint32_t le32(const unsigned char *p)
{
    return le16(p) | ((uint32_t)le16(p+2) << 16);
}

static uint32_t be32(const unsigned char *p)
{
    return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

/* CRC32 checks the bytes stored in each ZIP member, including compressed
 * DDS data. Keep the tables local to the handle used by each thread. */
static void make_crc_table(TexPack *p)
{
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t v = i;
        for (int j = 0; j < 4; ++j) {
            for (int k = 0; k < 8; ++k) v = (v >> 1) ^ (v & 1 ? 0xedb88320u : 0);
            p->crc_table[j][i] = v;
        }
    }
}

static uint32_t checksum(const TexPack *p, const unsigned char *s, uint32_t n)
{
    const uint32_t (*t)[256] = p->crc_table;
    uint32_t v = ~0u;
    for (; n >= 4; s += 4, n -= 4) {
        v ^= le32(s);
        v = t[3][v & 255] ^ t[2][v >> 8 & 255] ^ t[1][v >> 16 & 255] ^ t[0][v >> 24];
    }
    while (n--) v = t[0][(v ^ *s++) & 255] ^ (v >> 8);
    return ~v;
}

static bool image_ok(const unsigned char *b, uint32_t n, int dds)
{
    if (!dds) {
        if (n < 57 || memcmp(b, "\211PNG\r\n\032\n\0\0\0\rIHDR", 16) ||
            memcmp(b+n-12, "\0\0\0\0IEND\256\102\140\202", 12)) return false;
        uint32_t w = be32(b+16), h = be32(b+20);
        if (!w || !h || w > MAX_AXIS || h > MAX_AXIS || w*h > MAX_PIXELS ||
            b[24] != 8 || b[25] > 6 || b[25] == 1 || b[25] == 5 ||
            b[26] || b[27] || b[28] > 1) return false;
        /* Check chunk boundaries without decoding all pixels at install. */
        bool data = false;
        for (uint32_t at = 33; at < n-12;) {
            if (n-at < 24) return false;
            uint32_t bytes = be32(b+at);
            if (bytes > n-at-24 || !memcmp(b+at+4, "IHDR", 4) || !memcmp(b+at+4, "IEND", 4))
                return false;
            if (bytes && !memcmp(b+at+4, "IDAT", 4)) data = true;
            at += bytes+12;
        }
        return data;
    }
    /* Only a single 2D BC7_UNORM surface, with its optional mip chain. */
    if (n < 148 || memcmp(b, "DDS ", 4) || le32(b+4) != 124 || le32(b+76) != 32 ||
        !(le32(b+80) & 4) || le32(b+24) > 1 ||
        memcmp(b+84, "DX10", 4) || le32(b+128) != 98 || le32(b+132) != 3 ||
        le32(b+136) || le32(b+140) != 1) return false;
    uint32_t h = le32(b+12), w = le32(b+16), levels = le32(b+28);
    if (!w || !h || w > MAX_AXIS || h > MAX_AXIS || w*h > MAX_PIXELS ||
        !levels || levels > 14) return false;
    uint32_t bytes = 148;
    for (uint32_t i = 0; i < levels; ++i) {
        bytes += ((w+3)/4) * ((h+3)/4) * 16;
        if (w == 1 && h == 1 && i+1 != levels) return false;
        if (w > 1) w /= 2;
        if (h > 1) h /= 2;
    }
    return n == bytes;
}

static unsigned char *read_entry(TexPack *p, const Entry *e,const unsigned char *expected)
{
    unsigned char hdr[30], name[MAX_PATH_BYTES];
    FILE *f = p->file;
    if (fseek(f, e->offset, SEEK_SET) || fread(hdr, 1, sizeof hdr, f) != sizeof hdr ||
        le32(hdr) != 0x04034b50 || le16(hdr+6) != e->flags || le16(hdr+8) != e->method ||
        le16(hdr+26) != e->name_length) return NULL;
    if (!(e->flags & 8) && (le32(hdr+14) != e->crc || le32(hdr+18) != e->compressed ||
                            le32(hdr+22) != e->size)) return NULL;
    uint16_t extra = le16(hdr+28);
    if (e->offset + sizeof hdr + e->name_length + extra + e->compressed > p->end ||
        fread(name, 1, e->name_length, f) != e->name_length ||
        checksum(p, name, e->name_length) != e->name_crc ||
        (expected && memcmp(name,expected,e->name_length)) ||
        (extra && fseek(f, extra, SEEK_CUR))) return NULL;
    unsigned char *out = malloc(e->size);
    if (!out) return NULL;
    unsigned char *src = e->method ? malloc(e->compressed) : out;
    bool ok = src && fread(src, 1, e->compressed, f) == e->compressed;
    if (e->method) {
        if (ok) ok = stbi_zlib_decode_noheader_buffer((char *)out, (int)e->size,
                          (const char *)src, (int)e->compressed) == (int)e->size;
        free(src);
    }
    if (ok && (expected || image_ok(out, e->size, e->dds)) && checksum(p, out, e->size) == e->crc)
        return out;
    free(out);
    return NULL;
}

static bool number(const char **s, long max, int separator)
{
    if (**s < '0' || **s > '9') return false;
    char *end;
    long n = strtol(*s, &end, 10);
    if (!n || n > max || *end != separator) return false;
    *s = end + (separator != 0);
    return true;
}

/* Match whole directory components in the normalized scratch path. Folder
 * names only hint at use, and never affect the texture's lookup key. */
static unsigned preload_group(char *path)
{
    unsigned group = TEXPACK_OTHER;
    char *slash;
    while ((slash = strchr(path, '/'))) {
        *slash = 0;
        if (!strcmp(path, "locale") && strncmp(slash+1, "english/", 8))
            return TEXPACK_LOCALE;
        if (!strcmp(path, "ui") || !strcmp(path, "text") || !strcmp(path, "title") ||
            !strcmp(path, "menu") || !strcmp(path, "menus")) group = TEXPACK_UI;
        else if (!strcmp(path, "hud") || !strcmp(path, "items")) group = TEXPACK_HUD;
        else if (!strcmp(path, "effect") || !strcmp(path, "effects")) group = TEXPACK_EFFECT;
        else if (!strcmp(path, "characters") || !strcmp(path, "karts")) group = TEXPACK_CHARACTER;
        else if (!strcmp(path, "coursepreviews") || !strcmp(path, "courselogo") ||
                 !strcmp(path, "courses")) group = TEXPACK_COURSE;
        path = slash+1;
    }
    return group;
}

static bool texture_name(Entry *e, const unsigned char *path)
{
    char name[MAX_PATH_BYTES+1];
    for (unsigned i = 0; i < e->name_length; ++i) {
        unsigned char c = path[i];
        if (!c) return false;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        name[i] = c == '\\' ? '/' : (char)c;
    }
    name[e->name_length] = 0;
    char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    size_t n = strlen(base);
    if (n < 4 || n-4 >= sizeof e->stem || strncmp(base, "tex1_", 5)) return false;
    e->dds = !strcmp(base+n-4, ".dds");
    if (!e->dds && strcmp(base+n-4, ".png")) return false;
    base[n-4] = 0;
    const char *s = base + 5, *hex = "0123456789abcdef";
    if (!number(&s, 1024, 'x') || !number(&s, 1024, '_')) return false;
    if (!strncmp(s, "m_", 2)) s += 2;
    if (strspn(s, hex) != 16 || s[16] != '_') return false;
    s += 17;
    if (strspn(s, hex) == 16 && s[16] == '_') s += 17;
    size_t digits = strspn(s, "0123456789");
    if (!digits || digits > 2) return false;
    /* GX: I4 through RGBA8, indexed CI4/CI8/CI14 and CMPR. */
    int format = (int)strtol(s, NULL, 10);
    if (format == 7 || (format > 10 && format != 14)) return false;
    s += digits;
    char *suffix = base + (s - base);
    if (!strncmp(s, "_arb", 4)) s += 4;
    if (*s) {
        if (strncmp(s, "_mip", 4) || e->dds) return false;
        const char *level = s + 4;
        if (!number(&level, 13, 0)) return false;
        e->mip = 1;
    }
    memmove(suffix, s, strlen(s)+1);
    strcpy(e->stem, base);
    /* The supplied ZIPs contain both hand-rendered and upscaled alternatives,
     * plus duplicates in localized folders. Prefer the generic US artwork. */
    e->priority = strstr(name, "a_rerendered/") ? 2 : strstr(name, "locale/") ? 0 : 1;
    e->group = preload_group(name);
    return true;
}

static int compare(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    int c = strcmp(x->stem, y->stem);
    if (c) return c;
    if (x->priority != y->priority) return (int)y->priority - x->priority;
    return (x->offset > y->offset) - (x->offset < y->offset);
}

static bool index_entries(TexPack *p, const unsigned char *dir, size_t len, unsigned files,
                          ZipVisitor visit,void *context,int (*cancelled)(void))
{
    uint64_t total = 0, compressed = 0;
    for (unsigned i = 0; i < files; ++i) {
        if (len < 46 || le32(dir) != 0x02014b50 || le16(dir+34)) return false;
        Entry e = {.flags = le16(dir+8), .method = le16(dir+10), .crc = le32(dir+16),
                   .compressed = le32(dir+20), .size = le32(dir+24),
                   .name_length = le16(dir+28), .offset = le32(dir+42)};
        size_t bytes = 46 + e.name_length + le16(dir+30) + le16(dir+32);
        if (bytes > len || !e.name_length || e.name_length > MAX_PATH_BYTES ||
            e.offset >= p->end || e.compressed > p->end - e.offset) return false;
        if (visit && ((cancelled && cancelled()) || memchr(dir+46,0,e.name_length) ||
            (le32(dir+38)>>28)==10)) return false; /* Unix symlink */
        if (visit && dir[45+e.name_length]=='/') {
            char folder[MAX_PATH_BYTES+1];
            memcpy(folder,dir+46,e.name_length);
            folder[e.name_length]=0;
            if (e.size || !visit(context,folder,NULL,0)) return false;
        } else if (visit || texture_name(&e, dir+46)) {
            total += e.size;
            compressed += e.compressed;
            if ((e.flags & ~0x80e) || (e.method && e.method != 8) ||
                (!e.method && e.size != e.compressed) || !e.size || !e.compressed ||
                e.size > (visit ? 96u<<20 : MAX_FILE) || e.compressed > (visit ? 96u<<20 : MAX_FILE) ||
                total > (visit ? 512u<<20 : UINT32_MAX) || compressed > p->end) return false;
            e.name_crc = checksum(p, dir+46, e.name_length);
            if (visit) {
                char name[MAX_PATH_BYTES+1];
                memcpy(name,dir+46,e.name_length);
                name[e.name_length]=0;
                unsigned char *data=read_entry(p,&e,dir+46);
                if (!data) return false;
                int ok=visit(context,name,data,e.size);
                free(data);
                if (!ok) return false;
                ++p->count;
            } else p->entries[p->count++] = e;
        }
        dir += bytes;
        len -= bytes;
    }
    return !len && p->count;
}

static TexPack *load(const char *path, bool validate, int (*cancelled)(void),
                     ZipVisitor visit,void *context)
{
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    TexPack *p = NULL;
    unsigned char *tail = NULL, *dir = NULL;
    if (fseek(file, 0, SEEK_END)) goto fail;
    long size = ftell(file);
    if (size < 22 || size > TEXPACK_MAX_ZIP) goto fail;
    unsigned len = size < 65535+22 ? (unsigned)size : 65535+22;
    tail = malloc(len);
    if (!tail || fseek(file, size-len, SEEK_SET) || fread(tail, 1, len, file) != len) goto fail;
    int pos = (int)len - 22;
    while (pos >= 0 && (le32(tail+pos) != 0x06054b50 ||
                        pos + 22 + le16(tail+pos+20) != (int)len)) --pos;
    if (pos < 0) goto fail;
    const unsigned char *end = tail+pos;
    unsigned files = le16(end+10);
    uint32_t bytes = le32(end+12), offset = le32(end+16);
    if (le32(end+4) || !files || files > MAX_FILES || le16(end+8) != files ||
        bytes < 46*files || bytes > MAX_DIRECTORY ||
        (uint64_t)offset + bytes != (uint64_t)(size-len+pos)) goto fail;
    dir = malloc(bytes);
    if (!dir || fseek(file, offset, SEEK_SET) || fread(dir, 1, bytes, file) != bytes) goto fail;
    p = calloc(1, sizeof *p + sizeof(Entry)*files);
    if (!p) goto fail;
    p->file = file;
    p->end = offset;
    make_crc_table(p);
    if (!index_entries(p, dir, bytes, files, visit,context,cancelled)) goto fail;
    if (visit) {
        free(dir);
        free(tail);
        return p;
    }
    /* Scan in ZIP order once during install. Gameplay opens only the index. */
    if (validate) for (unsigned i = 0; i < p->count; ++i) {
        if (cancelled && cancelled()) goto fail;
        unsigned char *data = read_entry(p, p->entries+i,NULL);
        if (!data) goto fail;
        free(data);
    }
    qsort(p->entries, p->count, sizeof(Entry), compare);
    unsigned unique = 0;
    for (unsigned i = 0; i < p->count; ++i) {
        Entry *e = p->entries+i;
        if (unique && !strcmp(e->stem, p->entries[unique-1].stem)) continue;
        if (!e->mip) ++p->bases;
        p->entries[unique++] = *e;
    }
    if (!p->bases) goto fail;
    p->count = unique;
    free(dir);
    free(tail);
    return p;
fail:
    free(p);
    free(dir);
    free(tail);
    fclose(file);
    return NULL;
}

TexPack *texpack_open(const char *path) { return load(path, false, NULL,NULL,NULL); }

int zip_visit(const char *path,ZipVisitor visit,void *context,int (*cancelled)(void))
{
    if (!visit) return 0;
    TexPack *p=load(path,false,cancelled,visit,context);
    if (!p) return 0;
    texpack_close(p);
    return 1;
}

void texpack_close(TexPack *p)
{
    if (p) fclose(p->file);
    free(p);
}

unsigned texpack_count(const TexPack *p) { return p ? p->bases : 0; }

unsigned texpack_entries(const TexPack *p) { return p ? p->count : 0; }

const char *texpack_key(const TexPack *p, unsigned index, unsigned *bytes, unsigned *group)
{
    const Entry *e = index < texpack_entries(p) ? p->entries+index : NULL;
    if (e && e->mip) e = NULL;
    if (bytes) *bytes = e ? e->size : 0;
    if (group) *group = e ? e->group : 0;
    return e ? e->stem : NULL;
}

int texpack_validate_until(const char *path, int (*cancelled)(void))
{
    TexPack *p = load(path, true, cancelled,NULL,NULL);
    int count = (int)texpack_count(p);
    texpack_close(p);
    return count;
}

int texpack_validate(const char *path) { return texpack_validate_until(path, NULL); }

static const Entry *lookup(const TexPack *p, const char *stem)
{
    if (!stem) return NULL;
    unsigned lo = 0, hi = texpack_entries(p);
    while (lo < hi) {
        unsigned mid = (lo+hi)/2;
        int c = strcmp(stem, p->entries[mid].stem);
        if (!c) return p->entries+mid;
        if (c > 0) lo = mid+1;
        else hi = mid;
    }
    return NULL;
}

unsigned texpack_id(const TexPack *p, const char *stem)
{
    const Entry *e = lookup(p, stem);
    return e ? (unsigned)(e - p->entries) + 1 : 0;
}

int texpack_contains(const TexPack *p, const char *stem) { return lookup(p, stem) != NULL; }

unsigned texpack_member_crc(const TexPack *p, const char *stem)
{
    const Entry *e = lookup(p, stem);
    return e ? e->crc : 0;
}

unsigned char *texpack_read(TexPack *p, const char *stem, size_t *size, int *dds)
{
    const Entry *e = lookup(p, stem);
    unsigned char *data = e ? read_entry(p, e,NULL) : NULL;
    if (size) *size = data ? e->size : 0;
    if (dds) *dds = data ? e->dds : 0;
    return data;
}
