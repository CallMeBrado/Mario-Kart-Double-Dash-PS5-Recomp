/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* GCN runtime audio backend. Call open/close from the lifecycle thread with
 * the disc available. A host build clocks the same mix silently. */
bool audio_open();
void audio_close();
unsigned audio_peak();  /* largest absolute PCM sample since the previous read */
