// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from ChanseyIsTheBest/peggle2-nx (GPL-3.0) for Peggle-2-Recomp.
#pragma once

#include <cstdint>

namespace peggle2::mm {

// Configures whether the Magical Masters VFS overlay was mounted for this session.
// Must be set before Runtime::Setup() and never toggled without restart.
void SetModConfigured(bool enabled);
bool IsModConfigured();

// True if Magical Masters overlay is configured AND PS4 content is active in the archive.
bool IsModActive();
int SelectedMasterSlot();
void RequestMasterSlot(int slot);
uint32_t MasterSlotCount();
bool HasSixCostumes();
uint32_t GetMasterCount();
uint32_t GetLobbyButtonCount();

// Helpers for cheats.cpp / rex_engine_monitor.cpp interoperability.
bool IsPurplePegsVtable(uint32_t vtable_ea);
uint64_t GetTextureWriteCount();

}  // namespace peggle2::mm
