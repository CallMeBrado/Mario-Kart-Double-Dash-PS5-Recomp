// SPDX-License-Identifier: GPL-3.0-or-later
#include "../guest/finish_clock.h"
#include <cassert>

int main() {
    FinishClock first;
    assert(first.update(12000,0)==0 && !first.expired(12000));
    assert(first.update(12001,1)==45);
    assert(first.update(12060,2)==45);
    assert(first.update(12061,2)==44);
    assert(first.update(14700,3)==1); // The third finisher cannot extend the clock.
    assert(first.update(14701,3)==0 && first.expired(14701));

    FinishClock podium;
    assert(podium.update(100,1)==45);
    assert(podium.update(400,3)==30);
    assert(podium.update(460,5)==29);
    assert(podium.update(2199,5)==1 && !podium.expired(2199));
    assert(podium.update(2200,5)==0 && podium.expired(2200));
    FinishClock tied;
    assert(tied.update(600,3)==30);
}
