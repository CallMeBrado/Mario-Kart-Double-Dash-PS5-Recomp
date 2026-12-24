/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Decode only in-memory PNGs and ZIP deflate streams. Keep large or
 * malformed images from consuming the console heap during an upload. */
#include <stdlib.h>
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS 8192
#define STBI_MALLOC(n) ((size_t)(n) <= 128u*1024*1024 ? malloc(n) : NULL)
#define STBI_REALLOC(p,n) ((size_t)(n) <= 128u*1024*1024 ? realloc(p,n) : NULL)
#define STBI_FREE(p) free(p)
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb_image.h"
