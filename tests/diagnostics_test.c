/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "reports/diagnostics.h"
#include <assert.h>

static ReportDiagnostics d;
static uint64_t now;
static unsigned frames, target;
static const char *stage;

/* Run some seconds at one frame rate, ticking 60 times a second. */
static void play(unsigned seconds, unsigned fps)
{
    const unsigned first = frames;
    for (unsigned i = 1; i <= seconds * 60; ++i) {
        now += i % 3 ? 16667 : 16666;
        frames = first + i * fps / 60;
        report_measure(&d, now, true, frames, target, stage);
    }
}

static void reset(unsigned goal, const char *where)
{
    d = (ReportDiagnostics){0};
    now = 5000000;
    frames = 100;
    target = goal;
    stage = where;
    report_measure(&d, now, true, frames, target, stage);
}

static void normal(void)
{
    reset(60, "");
    play(30, 60);
    play(20, 50);
    assert(d.fps10 == 500 && !d.low && !d.freezes && !d.errors && !d.used && !d.urgent && !d.issue[0]);
    /* Menus and loading are not judged. */
    target = 0;
    play(20, 12);
    assert(!d.low && !d.slow && d.fps10 == 120);
    /* Four slow seconds are not enough. */
    target = 60;
    play(4, 30);
    play(1, 60);
    play(4, 30);
    assert(!d.low && !d.urgent);
}

static void slow(void)
{
    reset(60, "Baby Park");
    assert(!strcmp(d.alerts, "[Alert] Baby Park | Now here\\n") && !d.urgent);
    play(6, 30);
    assert(d.low == 1 && d.slow && d.urgent && strstr(d.issue, "of 60"));
    play(20, 30);
    assert(d.low == 1);
    play(1, 60);
    assert(d.slow);
    play(3, 60);
    assert(!d.slow && strstr(d.alerts, "Baby Park | FPS recovered\\n"));
    play(6, 30);
    assert(d.low == 2);
    /* 30 is normal when the game aims for 30. */
    target = 30;
    play(10, 30);
    assert(d.low == 2 && !d.slow);
}

static void freeze(void)
{
    reset(0, "");
    play(9, 0);
    assert(!d.freezes && d.still >= 8);
    play(3, 0);
    assert(d.freezes == 1 && d.frozen && d.urgent && !d.low);
    play(30, 0);
    assert(d.freezes == 1 && d.still >= 41);
    play(1, 60);
    assert(!d.frozen && !d.still && strstr(d.alerts, "Frames resumed"));
    /* Neither rest mode nor a page of the port's own is a freeze. */
    play(8, 0);
    now += 3600 * UINT64_C(1000000);
    play(8, 0);
    report_measure(&d, now += 1000000, false, frames, target, stage);
    play(8, 0);
    assert(d.freezes == 1 && !d.frozen);
}

static void text(void)
{
    char json[512];
    reset(60, "A \"B\"\\\n");
    assert(!strcmp(d.stage, "A  B   "));
    report_error(&d, "call_indirect: no function at 80001234\n\"x\"");
    assert(d.errors == 1 && !strpbrk(d.issue, "\"\\\n"));
    const size_t first = d.used;
    report_error(&d, "Second");
    report_alerts_sent(&d, first);
    assert(!strcmp(d.alerts, "[Alert] A  B    | Second\\n") && d.used == strlen(d.alerts));
    report_alerts_sent(&d, 9999);
    assert(!d.used && !d.alerts[0]);
    /* A full buffer keeps whole lines. */
    for (int i = 0; i < 100; ++i) report_error(&d, "Again and again and again");
    assert(d.errors == 102 && d.used < sizeof d.alerts && d.used == strlen(d.alerts));
    assert(!strcmp(d.alerts + d.used - 2, "\\n"));
    /* The largest values fit. */
    memset(d.stage, 's', sizeof d.stage - 1);
    memset(d.issue, 'i', sizeof d.issue - 1);
    d.fps10 = d.target = d.low = d.freezes = d.errors = d.still = UINT32_MAX;
    assert(report_diagnostics(json, sizeof json, &d));
    assert(!report_diagnostics(json, 100, &d));
}

int main(void)
{
    normal();
    slow();
    freeze();
    text();
    puts("Diagnostics tests passed");
}
