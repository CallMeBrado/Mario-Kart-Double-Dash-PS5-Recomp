// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// One RaceDirector update per simulation tick. Do not use a display
// clock here: one console may interpolate while another runs at 60 Hz.
struct FinishClock {
    unsigned deadline=0;
    unsigned update(unsigned tick,unsigned done) {
        if (done && !deadline) deadline=tick+45*60;
        if (done>=3 && deadline>tick+30*60) deadline=tick+30*60;
        return deadline>tick ? (deadline-tick+59)/60 : 0;
    }
    bool expired(unsigned tick) const { return deadline && tick>=deadline; }
};
