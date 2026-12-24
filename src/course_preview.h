/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
void course_previews_load(const char *iso);
/* Zero-based index in cup order. NULL if the preview was unavailable. */
const uint32_t *course_preview(unsigned index);
