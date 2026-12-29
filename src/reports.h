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
/* Display thread. Set screenshot and Live View permission before
 * reports_tick. Live View asks for pictures only while the maintainer is
 * watching this session. Only consume game pixels, never a settings, setup,
 * account or system surface. Each ticket is returned once with the buffer and
 * size to fill, either size below. Write tightly packed, top-down RGB24
 * pixels and give the ticket, or drop it on a failed readback.
 * Late completion after cancellation or the two-second deadline is ignored. */
enum { REPORT_SHOT_W=480, REPORT_SHOT_H=270, REPORT_SHOT_BYTES=REPORT_SHOT_W*REPORT_SHOT_H*3,
       REPORT_LIVE_W=1280, REPORT_LIVE_H=720 };
void reports_screenshots(bool enabled);
void reports_live_view(bool enabled);
unsigned reports_want_frame(unsigned char **rgb, int *width, int *height);
void reports_give_frame(unsigned ticket);
void reports_drop_frame(unsigned ticket);
/* Before each tick: the game's own frame counter, the frame rate it should
 * have now (0 not to judge it) and where the player is, such as a course. The
 * text is a fixed name and never anything the player typed. */
void reports_game(unsigned frames, unsigned target, const char *stage);
/* Display thread only. A fixed message about something that went wrong. */
void reports_problem(const char *message);
/* Any thread. Save a crash report for the next start, as the game is about to
 * end. Nothing is written while anonymous logs are off. */
void reports_fatal(const char *message);
int reports_status(void);
/* The newest release. Checked every 30 minutes while anonymous logs are on. */
const ReportUpdate *reports_update(void);
/* The player asked. Checks on the next tick, at most once in ten seconds. */
void reports_check_update(void);
/* Take a notice received since the last call. Each one is returned once. */
bool reports_notice(char *out, size_t size);
void reports_shutdown(void);

#endif
