/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "online.h"
#include "netplay.h"

/* Display thread only. Coordinates are relative to the full 1080p canvas. */
void nameplates_draw(const OnlineView *view,const NetTag *tags,uint32_t *pixels,
                     int stride,int wide,int gpu);
