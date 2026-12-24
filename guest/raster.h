// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include "post.h"

namespace raster {
struct Prepared;
void configure(int height);
// A prepared list borrows the matching batch until submit returns.
void prepare(const gx::Batch &batch,std::shared_ptr<Prepared> &slot);
bool submit(const gx::Batch &batch,bool render,const Prepared *plan=nullptr);
void present(uint32_t *dst,int stride,post::Settings filters={});
void shutdown();
}
