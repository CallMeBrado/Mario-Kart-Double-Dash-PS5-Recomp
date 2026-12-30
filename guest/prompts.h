// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace gx { struct Batch; struct TexData; }
namespace prompts {
// Embedded English message tables in the supported GM4E01 executable.
constexpr uint32_t message_base=0x802eb000;
void patch_messages(uint8_t *base);
void label_controller(gx::TexData &out,int style);
bool is_diagram(const gx::TexData &texture);
bool is_button(const gx::TexData &texture);
void apply(gx::Batch &batch, int height);
}
