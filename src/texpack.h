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

/* One reader per handle. The key is the Dolphin filename stem without
 * extension or _arb, including _mipN for individual PNG levels.
 * On success free() the returned file bytes. */
unsigned char *texpack_read(TexPack *pack, const char *stem, size_t *size, int *dds);

#ifdef __cplusplus
}
#endif
