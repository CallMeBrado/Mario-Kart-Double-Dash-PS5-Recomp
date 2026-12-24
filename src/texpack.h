/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { TEXPACK_MAX_ZIP = 1459978240 };
typedef struct TexPack TexPack;

/* Validate the selected ZIP's texture records before publishing an upload.
 * Return the number of distinct base textures, or 0 on error/cancellation. */
int texpack_validate(const char *path);
int texpack_validate_until(const char *path, int (*cancelled)(void));

/* Opening reads only the directory. The index is immutable until closed. */
TexPack *texpack_open(const char *path);
void texpack_close(TexPack *pack);
unsigned texpack_count(const TexPack *pack);
int texpack_contains(const TexPack *pack, const char *stem);
/* CRC32 of the selected archive member, or zero for a missing entry. */
unsigned texpack_member_crc(const TexPack *pack, const char *stem);

/* Directory hints for preload scheduling only. Unknown folders remain usable. */
enum {
    TEXPACK_UI, TEXPACK_HUD, TEXPACK_EFFECT, TEXPACK_CHARACTER,
    TEXPACK_COURSE, TEXPACK_OTHER, TEXPACK_LOCALE, TEXPACK_GROUPS
};
/* Sorted, unique entries include mip levels. IDs are 1 + index, or 0 for a
 * miss. Only base entries return a key, valid until the handle is closed.
 * Optional outputs are the uncompressed ZIP member length and folder group. */
unsigned texpack_entries(const TexPack *pack);
unsigned texpack_id(const TexPack *pack, const char *stem);
const char *texpack_key(const TexPack *pack, unsigned index, unsigned *bytes, unsigned *group);

/* One reader per handle. The key is the Dolphin filename stem without
 * extension or _arb, including _mipN for individual PNG levels.
 * On success free() the returned file bytes. */
unsigned char *texpack_read(TexPack *pack, const char *stem, size_t *size, int *dds);

#ifdef __cplusplus
}
#endif
