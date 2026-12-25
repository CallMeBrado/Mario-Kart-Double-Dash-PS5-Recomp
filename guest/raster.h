// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include "post.h"
#include "netplay.h"

namespace raster {
struct Prepared;
void configure(int height,bool widescreen);
// A prepared list borrows the matching batch until submit returns.
void prepare(const gx::Batch &batch,std::shared_ptr<Prepared> &slot);
bool submit(const gx::Batch &batch,bool render,const Prepared *plan=nullptr,NetTag *tags=nullptr);
// The debug overlay needs to know where the game put its race HUD.
bool present(uint32_t *dst,int stride,post::Settings filters={});
bool results_visible();
bool compact_visible();
void shutdown();
}
