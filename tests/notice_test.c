/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A dashboard message must never cover an online race. It waits, then
 * appears once online play ends. */
#include "../src/app.c"
#include <assert.h>

static OnlineView view;
static bool waiting;
const OnlineView *online_view(void) { return &view; }
bool reports_notice(char *out,size_t size)
{
    if (!waiting) return false;
    waiting=false;
    snprintf(out,size,"Hello");
    return true;
}

int main(void)
{
    const uint64_t second=1000000;
    Ui *u=&app.ui;
    u->notifications=1;
    show_notice(second);
    assert(!u->notice[0]);

    /* Everything from the online menu to the results holds it. */
    waiting=true;
    for (unsigned phase=NET_OFF;phase<=NET_FRIENDS;phase++) {
        if (phase==NET_OFF || phase==NET_HINT) continue;
        view.phase=phase;
        assert(online_play()); /* also keeps Live View from uploading */
        show_notice(2*second);
        assert(!u->notice[0] && waiting);
    }
    /* Player selection only offers online play. */
    view.phase=NET_HINT;
    assert(!online_play());
    show_notice(60*second);
    assert(!strcmp(u->notice,"Hello") && !waiting);
    show_notice(68*second-1);
    assert(u->notice[0]);
    show_notice(68*second);
    assert(!u->notice[0]);

    /* Going online or switching notifications off hides one at once. */
    for (int off=0;off<2;off++) {
        waiting=true;
        show_notice(70*second);
        assert(u->notice[0]);
        if (off) u->notifications=0;
        else view.phase=NET_RACE;
        waiting=true;
        show_notice(71*second);
        assert(!u->notice[0] && waiting);
        view.phase=NET_OFF;
    }
    u->notifications=1;
    show_notice(72*second);
    assert(u->notice[0]);
    puts("Dashboard messages stay out of online play");
}
