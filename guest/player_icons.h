// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace gx { struct Batch; }
namespace player_icons {
// Adapt controller art and button prompts before either renderer sees the batch.
void apply(gx::Batch &batch, int height=1440);
}
