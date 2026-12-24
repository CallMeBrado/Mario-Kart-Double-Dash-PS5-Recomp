// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace gx { struct Batch; }
namespace player_icons {
// Replace the player-count icon at upload, before either renderer sees it.
void apply(gx::Batch &batch, int height=1440);
}
