/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <cstdint>

/* GCN runtime audio backend. Call open/close from the lifecycle thread with
 * the disc available. A host build clocks the same mix silently. */
bool audio_open();
void audio_close();
unsigned audio_peak();  /* largest absolute PCM sample since the previous read */
void audio_set_volume(unsigned percent);

// The mixer owns the ramp, so updates from the UI cannot split a stereo pair.
struct AudioGain {
    static constexpr unsigned frames = 256;
    AudioGain();
    void apply(int16_t (&stereo)[frames * 2]);
private:
    int current;
};
