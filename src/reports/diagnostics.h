/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What went wrong during a run, for the dashboard: slow and frozen games,
 * errors, and where the player was. The limits were checked against real
 * player reports, so an ordinary run has no flags. One owner, no I/O. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    REPORT_FREEZE_SECONDS = 10, /* without a new game frame */
    REPORT_LOW_PERCENT = 75,    /* of the target FPS */
    REPORT_LOW_SECONDS = 5
};

typedef struct {
    char stage[48], issue[96];
    char alerts[640];           /* log lines not delivered yet, escaped for JSON */
    size_t used;
    unsigned fps10, target, low, freezes, errors, still; /* still: seconds since the last frame */
    bool slow, frozen, urgent;  /* urgent: a problem the server has not seen */
    /* Measuring. */
    bool running;
    unsigned frames, seen, windows, good;
    uint64_t mark, last, moved;
} ReportDiagnostics;

/* Printable ASCII that needs no escaping in JSON. */
static inline void report_plain(char *dst, size_t size, const char *src)
{
    size_t n = 0;
    for (; src[n] && n + 1 < size; ++n) {
        const char c = src[n];
        dst[n] = c < ' ' || c > '~' || c == '"' || c == '\\' ? ' ' : c;
    }
    dst[n] = 0;
}

static inline void report_alert(ReportDiagnostics *d, const char *text)
{
    /* A full buffer loses the newest lines. The counts still have them. */
    const size_t room = sizeof d->alerts - d->used;
    const int n = snprintf(d->alerts + d->used, room, "[Alert] %s%s%s\\n",
                           d->stage, d->stage[0] ? " | " : "", text);
    if (n > 0 && (size_t)n < room) d->used += (size_t)n;
    else d->alerts[d->used] = 0;
}

static inline void report_issue(ReportDiagnostics *d, const char *text)
{
    report_plain(d->issue, sizeof d->issue, text);
    report_alert(d, d->issue);
    d->urgent = true;
}

/* A fixed message from the port or its runtime. Nothing the player typed. */
static inline void report_error(ReportDiagnostics *d, const char *text)
{
    ++d->errors;
    report_issue(d, text);
}

/* The server has the first n bytes of the alerts. */
static inline void report_alerts_sent(ReportDiagnostics *d, size_t n)
{
    if (n > d->used) n = d->used;
    memmove(d->alerts, d->alerts + n, d->used - n + 1);
    d->used -= n;
}

/* frames counts the game's own frames since it started. A target of 0 means
 * that the frame rate is not judged now, as in menus and loading. */
static inline void report_measure(ReportDiagnostics *d, uint64_t now, bool running,
                                  unsigned frames, unsigned target, const char *stage)
{
    const uint64_t second = 1000000;
    char place[sizeof d->stage];
    report_plain(place, sizeof place, stage);
    if (strcmp(place, d->stage)) {
        memcpy(d->stage, place, sizeof place);
        report_alert(d, place[0] ? "Now here" : "Left the stage");
    }
    /* The console slept, or the port showed a page of its own. */
    const bool gap = d->running && (now < d->last || now - d->last > 3 * second);
    const bool begin = running && (!d->running || gap);
    const bool moved = frames != d->seen;
    d->last = now;
    d->seen = frames;
    if (d->frozen && (moved || !running || gap)) {
        d->frozen = false;
        if (moved) report_alert(d, "Frames resumed");
    }
    d->running = running;
    if (!running || begin || moved) d->moved = now;
    d->still = (unsigned)((now - d->moved) / second);
    if (!running || begin || target != d->target) {
        d->target = running ? target : 0;
        d->slow = false;
        d->windows = d->good = d->fps10 = 0;
        d->frames = frames;
        d->mark = now;
        return;
    }
    if (d->still >= REPORT_FREEZE_SECONDS && !d->frozen) {
        ++d->freezes;
        d->frozen = true;
        report_issue(d, "Possible freeze: no new frames for 10 seconds");
    }
    const uint64_t span = now - d->mark;
    if (span < second) return;
    d->fps10 = (unsigned)(((uint64_t)(frames - d->frames) * 10 * second + span / 2) / span);
    d->frames = frames;
    d->mark = now;
    /* Without any frame it is loading or frozen, not slow. */
    if (!target || !d->fps10) {
        d->windows = d->good = 0;
        return;
    }
    if (d->fps10 * 10 >= REPORT_LOW_PERCENT * target) {
        d->windows = 0;
        if (d->slow && ++d->good == 2) {
            d->slow = false;
            report_alert(d, "FPS recovered");
        }
        return;
    }
    d->good = 0;
    if (++d->windows < REPORT_LOW_SECONDS || d->slow) return;
    char text[64];
    snprintf(text, sizeof text, "Low FPS for 5 seconds: %u.%u of %u", d->fps10 / 10, d->fps10 % 10, target);
    ++d->low;
    d->slow = true;
    report_issue(d, text);
}

static inline size_t report_diagnostics(char *dst, size_t size, const ReportDiagnostics *d)
{
    const int n = snprintf(dst, size,
        "{\"stage\":\"%s\",\"fps\":%u.%u,\"target\":%u,\"low_fps\":%u,\"stalls\":%u,\"errors\":%u,"
        "\"slow\":%s,\"stalled\":%s,\"stalled_seconds\":%u,\"last_issue\":\"%s\"}",
        d->stage, d->fps10 / 10, d->fps10 % 10, d->target, d->low, d->freezes, d->errors,
        d->slow ? "true" : "false", d->frozen ? "true" : "false", d->still, d->issue);
    return n > 0 && (size_t)n < size ? (size_t)n : 0;
}
