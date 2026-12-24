/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MKDD_REPORTS_H
#define MKDD_REPORTS_H

#include <stdbool.h>
#include <stdint.h>

enum {
    REPORTS_OFFLINE = -2, /* host builds have no network transport */
    REPORTS_FAILED = -1,
    REPORTS_OFF = 0,
    REPORTS_PENDING = 1,
    REPORTS_DELIVERED = 2
};

/* Main thread only, once per frame. No file access or network waits on this
 * thread. boot_status 0 = ready, 1 = booting, 2 = in game, negative = stopped. */
void reports_tick(bool enabled, uint64_t now_us, unsigned fps, unsigned render_height,
                  unsigned pad_mask, uint32_t boot_pc, int boot_status);
int reports_status(void);
void reports_shutdown(void);

#endif
