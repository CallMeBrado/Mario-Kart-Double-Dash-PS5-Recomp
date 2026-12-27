/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MKDD_REPORTS_H
#define MKDD_REPORTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    REPORTS_OFFLINE = -2, /* host builds have no network transport */
    REPORTS_FAILED = -1,
    REPORTS_OFF = 0,
    REPORTS_PENDING = 1,
    REPORTS_DELIVERED = 2
};

enum {
    UPDATE_OFF,                /* anonymous logs are off */
    UPDATE_OFFLINE,            /* built without the HTTPS transport */
    UPDATE_CHECKING,
    UPDATE_CURRENT,
    UPDATE_AVAILABLE,
    UPDATE_UNLISTED,           /* the server knows no release of this title */
    UPDATE_FAILED
};
typedef struct {
    int state;
    char latest[24], notes[2600]; /* set while CURRENT or AVAILABLE */
} ReportUpdate;


/* Main thread only, once per frame. No file access or network waits on this
 * thread. boot_status 0 = ready, 1 = booting, 2 = in game, negative = stopped. */
void reports_tick(bool enabled, uint64_t now_us, unsigned fps, unsigned render_height,
                  unsigned pad_mask, uint32_t boot_pc, int boot_status);
/* Display thread. Set screenshot permission before reports_tick. Only
 * consume game pixels, never a settings, setup, account or system surface.
 * Each ticket is returned once. Give a tightly packed, top-down RGB24
 * screenshot, or drop the ticket on a failed readback.
 * Late completion after cancellation or the two-second deadline is ignored. */
enum { REPORT_SHOT_W=480, REPORT_SHOT_H=270, REPORT_SHOT_BYTES=REPORT_SHOT_W*REPORT_SHOT_H*3 };
void reports_screenshots(bool enabled);
unsigned reports_want_frame(void);
void reports_give_frame(unsigned ticket, const unsigned char *rgb);
void reports_drop_frame(unsigned ticket);
int reports_status(void);
/* The newest release. Checked every 30 minutes while anonymous logs are on. */
const ReportUpdate *reports_update(void);
/* The player asked. Checks on the next tick, at most once in ten seconds. */
void reports_check_update(void);
/* Take a notice received since the last call. Each one is returned once. */
bool reports_notice(char *out, size_t size);
void reports_shutdown(void);

#endif
