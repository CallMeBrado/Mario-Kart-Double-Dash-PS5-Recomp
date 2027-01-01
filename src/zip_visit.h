/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

/* Visit checked ZIP32 members one at a time. No extraction to host paths.
 * Directory names have a trailing slash and no payload. */
typedef int (*ZipVisitor)(void *,const char *,const unsigned char *,uint32_t);
int zip_visit(const char *path,ZipVisitor visit,void *context,int (*cancelled)(void));
