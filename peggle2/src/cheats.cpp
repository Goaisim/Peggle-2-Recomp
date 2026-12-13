#include "cheats.h"
#include "rex_engine_monitor.h"
#include "magical_masters.h"

#include "generated/default/peggle2_init.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>

// Verified guest functions in Peggle 2 (Xbox 360 PPC, big-endian)
DECLARE_REX_FUNC(sub_821D1140);  // GameRules::Tick
DECLARE_REX_FUNC(sub_821CBFC0);  // GameRules::OnShotFired
DECLARE_REX_FUNC(sub_821CD820);  // GameRules::RecountOrangePegs
DECLARE_REX_FUNC(sub_821CDDF8);  // GameRules::CheckExtremeFeverTrigger
DECLARE_REX_FUNC(sub_821D0898);  // GameRules::CheckWinOrLoss
DECLARE_REX_FUNC(sub_821CDED0);  // GameRules::EnterExtremeFever
DECLARE_REX_FUNC(sub_822B8190);  // MasterPower::Activate
DECLARE_REX_FUNC(sub_8215EC30);  // Peg::TriggerColorFlash

namespace peggle2::cheats {

std::atomic<bool> g_cheat_infinite_balls{false};
std::atomic<bool> g_cheat_all_powerups{false};
std::atomic<int> g_cheat_peg_color{kPegColorOff};
std::atomic<bool> g_cheats_suppressed{false};

namespace {

constexpr uint32_t kGuestHeapMin = 0x30000000u;
constexpr uint32_t kGuestHeapMax = 0x7FFF0000u;
constexpr uint32_t kMaxPegCount = 4096u;
constexpr uint32_t kNoopVtableFn = 0x82453B78u;

inline bool IsValidHeapPtr(uint32_t ea) {
  return ea >= kGuestHeapMin && ea < kGuestHeapMax && (ea & 0x3u) == 0u;
}

inline bool IsValidCodePtr(uint32_t ea) {
  return (ea - uint32_t(REX_CODE_BASE)) < uint32_t(REX_CODE_SIZE + REX_THUNK_RESERVE_SIZE) &&
         (ea & 0x3u) == 0u;
}

inline bool IsValidVtablePtr(uint32_t ea) {
  return IsValidCodePtr(ea) || IsValidHeapPtr(ea) ||
         (ea >= uint32_t(REX_IMAGE_BASE) && ea < uint32_t(REX_CODE_BASE) && (ea & 0x3u) == 0u);
}

inline int64_t NowSteadyMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

inline bool IsSuppressed() {
  return g_cheats_suppressed.load(std::memory_order_relaxed);
}

// Guest-only mutable state (touched strictly on the guest simulation thread under GameRules ticks).
struct GuestPegSnapshotState {
  uint32_t board = 0;
  uint32_t pegs_beg = 0;
  uint32_t first_peg = 0;
  int applied_mode = kPegColorOff;
  std::unordered_map<uint32_t, int32_t> orig_colors;  // peg_ptr -> orig_type (0..3)

  void Clear() {
    board = 0;
    pegs_beg = 0;
    first_peg = 0;
    applied_mode = kPegColorOff;
    orig_colors.clear();
  }
};

static GuestPegSnapshotState g_peg_snap;
static std::atomic<bool> g_beat_level_requested{false};
static std::atomic<bool> g_bypass_orange_guard{false};

// Shared snapshot & UI status (written from guest thread, read cleanly by UI/test thread).
static std::mutex g_status_mutex;
static char g_status_text[96]{};
static int64_t g_status_until_ms = 0;

static std::mutex g_snapshot_mutex;
static LiveCheatSnapshot g_live_snapshot{};
static int64_t g_last_rules_tick_ms = 0;

// Invokes a guest indirect function safely with an isolated copy of PPCContext.
void CallIndirectGuest1(const PPCContext& caller_ctx, uint8_t* base, uint32_t fn_addr, uint32_t r3) {
  if (!IsValidCodePtr(fn_addr) || !base) return;
  PPCFunc* fn = REX_LOOKUP_FUNC(base, fn_addr);
  if (!fn) {
    fn = rex::runtime::ResolveIndirectFunction(fn_addr);
  }
  if (!fn) return;
  PPCContext sub_ctx = caller_ctx;
  sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
  sub_ctx.r3.u64 = r3;
  sub_ctx.r4.u64 = 0;
  sub_ctx.r5.u64 = 0;
  fn(sub_ctx, base);
}

void CallIndirectGuest3(const PPCContext& caller_ctx, uint8_t* base, uint32_t fn_addr,
                        uint32_t r3, uint32_t r4, uint32_t r5) {
  if (!IsValidCodePtr(fn_addr) || !base) return;
  PPCFunc* fn = REX_LOOKUP_FUNC(base, fn_addr);
  if (!fn) {
    fn = rex::runtime::ResolveIndirectFunction(fn_addr);
  }
  if (!fn) return;
  PPCContext sub_ctx = caller_ctx;
  sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
  sub_ctx.r3.u64 = r3;
  sub_ctx.r4.u64 = r4;
  sub_ctx.r5.u64 = r5;
  fn(sub_ctx, base);
}

void CallDirectPegFlash(const PPCContext& caller_ctx, uint8_t* base, uint32_t peg_ptr) {
  if (!IsValidHeapPtr(peg_ptr) || !base) return;
  uint32_t vt = REX_LOAD_U32(peg_ptr + 0);
  if (!IsValidCodePtr(vt)) {
    PPCContext sub_ctx = caller_ctx;
    sub_ctx.r1.u32 = caller_ctx.r1.u32 - 128u;
    sub_ctx.r3.u64 = peg_ptr;
    __imp__sub_8215EC30(sub_ctx, base);
    return;
  }
  uint32_t slot148 = REX_LOAD_U32(vt + 148);
  if (IsValidCodePtr(slot148) && slot148 != kNoopVtableFn) {
    CallIndirectGuest1(caller_ctx, base, slot148, peg_ptr);
  }
}

bool ValidateBoardPegArray(uint32_t board, uint8_t* base,
                           uint32_t* out_beg, uint32_t* out_end) {
  if (!IsValidHeapPtr(board) || !base) return false;
  uint32_t beg = REX_LOAD_U32(board + 100);
  uint32_t end = REX_LOAD_U32(board + 104);
  if (!IsValidHeapPtr(beg) || !IsValidHeapPtr(end) || end < beg) return false;
  uint32_t bytes = end - beg;
  if ((bytes & 0x3u) != 0u || (bytes >> 2) > kMaxPegCount) return false;
  if (out_beg) *out_beg = beg;
  if (out_end) *out_end = end;
  return true;
}

bool ValidateGameRules(uint32_t gr, uint8_t* base, uint32_t* out_board) {
  if (!IsValidHeapPtr(gr) || !base) return false;
  uint32_t board = REX_LOAD_U32(gr + 984);
  if (!ValidateBoardPegArray(board, base, nullptr, nullptr)) return false;
  if (out_board) *out_board = board;
  return true;
}

int32_t ModeToPegType(int mode) {
  switch (mode) {
    case kPegColorPurple: return 2;
    case kPegColorGreen:  return 3;
    case kPegColorOrange: return 1;
    case kPegColorBlue:   return 0;
    default: return -1;
  }
}

bool ModeSuppressesOrangeWin(int mode) {
  return mode == kPegColorPurple || mode == kPegColorGreen || mode == kPegColorBlue;
}

uint32_t FindPrimaryMasterPower(uint32_t gr, uint32_t board, uint8_t* base) {
  if (IsValidHeapPtr(gr)) {
    uint32_t mp_beg = REX_LOAD_U32(gr + 852);
    uint32_t mp_end = REX_LOAD_U32(gr + 856);
    if (IsValidHeapPtr(mp_beg) && IsValidHeapPtr(mp_end) && mp_end > mp_beg &&
        ((mp_end - mp_beg) <= 16u * 4u) && ((mp_end - mp_beg) & 3u) == 0u) {
      for (uint32_t it = mp_beg; it < mp_end; it += 4u) {
        uint32_t mp = REX_LOAD_U32(it);
        if (IsValidHeapPtr(mp) && REX_LOAD_U8(mp + 4) != 0) {
          return mp;
        }
      }
      uint32_t first_mp = REX_LOAD_U32(mp_beg);
      if (IsValidHeapPtr(first_mp)) return first_mp;
    }
  }
  if (IsValidHeapPtr(board)) {
    uint32_t gr4 = REX_LOAD_U32(board + 4);
    if (IsValidHeapPtr(gr4) && gr4 > 636u) {
      uint32_t mpgr = gr4 - 636u;
      if (REX_LOAD_U32(mpgr + 844) == board) {
        uint32_t mp = REX_LOAD_U32(mpgr + 880);
        if (IsValidHeapPtr(mp)) return mp;
      }
    }
  }
  return 0;
}

void SyncInfiniteBallsOnRules(uint32_t gr, uint8_t* base, bool bump_if_zero) {
  if (!IsValidHeapPtr(gr) || !base) return;
  int32_t state = static_cast<int32_t>(REX_LOAD_U32(gr + 1036));
  if (state < 1 || state > 5) return;
  int32_t balls = static_cast<int32_t>(REX_LOAD_U32(gr + 1244));
  if (bump_if_zero && balls <= 0) {
    REX_STORE_U32(gr + 1244, 1u);
    uint32_t hud_ctrl = REX_LOAD_U32(gr + 1408);
    uint32_t hud_wgt = IsValidHeapPtr(hud_ctrl) ? REX_LOAD_U32(hud_ctrl + 40) : 0;
    if (IsValidHeapPtr(hud_wgt)) {
      int32_t hud_balls = static_cast<int32_t>(REX_LOAD_U32(hud_wgt + 28));
      if (hud_balls <= 0) {
        REX_STORE_U32(hud_wgt + 28, 1u);
      }
    }
  }
}

void EnsureMasterPowerReady(uint32_t gr, uint32_t board, const PPCContext& caller_ctx,
                            uint8_t* base, bool allow_activate) {
  if (!IsValidHeapPtr(gr) || !base) return;
  int32_t game_state = static_cast<int32_t>(REX_LOAD_U32(gr + 1036));
  if (game_state < 1 || game_state > 5) return;

  uint32_t mp = FindPrimaryMasterPower(gr, board, base);
  if (!IsValidHeapPtr(mp)) return;
  // Respect levels/Trials that do not grant a Master Power.
  if (REX_LOAD_U8(mp + 4) == 0) return;

  int32_t per_green = static_cast<int32_t>(REX_LOAD_U32(mp + 44));
  uint32_t mp_vt = REX_LOAD_U32(mp + 0);
  int32_t mp_state = static_cast<int32_t>(REX_LOAD_U32(mp + 16));
  const bool is_windy = (per_green < 0) || peggle2::mm::IsPurplePegsVtable(mp_vt);
  // Windy's PurplePegs stays in state 2 (active) with mTurns == -1 across the level.
  if (is_windy && mp_state == 2) {
    return;
  }

  int32_t min_turns = (per_green > 0) ? per_green : 1;
  int32_t cur_turns = static_cast<int32_t>(REX_LOAD_U32(mp + 40));
  if (cur_turns < min_turns) {
    REX_STORE_U32(mp + 40, static_cast<uint32_t>(min_turns));
    cur_turns = min_turns;
  }

  uint32_t hud = REX_LOAD_U32(mp + 24);
  if (IsValidHeapPtr(hud)) {
    REX_STORE_U8(hud + 138, 1u);
    REX_STORE_U8(hud + 139, 1u);
    REX_STORE_U32(hud + 168, static_cast<uint32_t>(cur_turns));
  }

  if (allow_activate && mp_state != 3) {
    PPCContext sub_ctx = caller_ctx;
    sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
    sub_ctx.r3.u64 = mp;
    __imp__sub_822B8190(sub_ctx, base);

    if (IsValidVtablePtr(mp_vt)) {
      uint32_t slot160 = REX_LOAD_U32(mp_vt + 160);
      if (IsValidCodePtr(slot160) && slot160 != kNoopVtableFn) {
        CallIndirectGuest1(caller_ctx, base, slot160, mp);
      }
      uint32_t slot176 = REX_LOAD_U32(mp_vt + 176);
      if (IsValidCodePtr(slot176) && slot176 != kNoopVtableFn) {
        CallIndirectGuest3(caller_ctx, base, slot176, mp, 0, 0);
      }
    }
    mp_state = static_cast<int32_t>(REX_LOAD_U32(mp + 16));
  }

  // Bjorn's UberGuide stores flag *(gun + 1543); ensure every aim turn gets the guide if cleared.
  if (game_state == 1 && mp_state == 3 && IsValidVtablePtr(mp_vt)) {
    uint32_t slot160 = REX_LOAD_U32(mp_vt + 160);
    if (slot160 == 0x821B4570u && IsValidHeapPtr(board)) {
      uint32_t gun = REX_LOAD_U32(board + 204);
      if (IsValidHeapPtr(gun) && REX_LOAD_U8(gun + 1543) == 0) {
        CallIndirectGuest1(caller_ctx, base, slot160, mp);
      }
    }
  }
}

void CountUnhitPegsForGuard(uint32_t board, uint8_t* base,
                            int32_t* out_unhit_any, int32_t* out_unhit_orig_orange) {
  int32_t unhit_any = 0;
  int32_t unhit_orig_orange = 0;
  uint32_t beg = 0, end = 0;
  if (ValidateBoardPegArray(board, base, &beg, &end)) {
    for (uint32_t it = beg; it < end; it += 4u) {
      uint32_t peg = REX_LOAD_U32(it);
      if (!IsValidHeapPtr(peg)) continue;
      uint32_t peg_state = REX_LOAD_U32(peg + 140);
      if (peg_state == 2u) continue;
      if (REX_LOAD_U8(peg + 132) != 0u) continue;
      int32_t cur_type = static_cast<int32_t>(REX_LOAD_U32(peg + 144));
      if (cur_type < 0 || cur_type > 3) continue;
      ++unhit_any;
      auto orig_it = g_peg_snap.orig_colors.find(peg);
      int32_t orig_type = (orig_it != g_peg_snap.orig_colors.end()) ? orig_it->second : cur_type;
      if (orig_type == 1) {
        ++unhit_orig_orange;
      }
    }
  }
  if (out_unhit_any) *out_unhit_any = unhit_any;
  if (out_unhit_orig_orange) *out_unhit_orig_orange = unhit_orig_orange;
}

void EnforceOrangePegWinGuard(uint32_t gr, uint32_t board, uint8_t* base) {
  if (g_bypass_orange_guard.load(std::memory_order_relaxed)) return;
  int mode = g_cheat_peg_color.load(std::memory_order_relaxed);
  if (!ModeSuppressesOrangeWin(mode)) return;
  if (!IsValidHeapPtr(gr) || !IsValidHeapPtr(board) || !base) return;
  int32_t state = static_cast<int32_t>(REX_LOAD_U32(gr + 1036));
  if (state < 1 || state > 5) return;

  int32_t unhit_any = 0;
  int32_t unhit_orig_orange = 0;
  CountUnhitPegsForGuard(board, base, &unhit_any, &unhit_orig_orange);
  if (unhit_any > 0) {
    int32_t safe_count = (unhit_orig_orange > 0) ? unhit_orig_orange : 1;
    REX_STORE_U32(gr + 1276, static_cast<uint32_t>(safe_count));
  }
}

void SyncPegColorOverride(uint32_t gr, uint32_t board, const PPCContext& caller_ctx, uint8_t* base) {
  uint32_t beg = 0, end = 0;
  if (!ValidateBoardPegArray(board, base, &beg, &end)) {
    g_peg_snap.Clear();
    return;
  }
  uint32_t first_peg = (beg < end) ? REX_LOAD_U32(beg) : 0;
  if (g_peg_snap.board != board || g_peg_snap.pegs_beg != beg ||
      g_peg_snap.first_peg != first_peg) {
    g_peg_snap.Clear();
    g_peg_snap.board = board;
    g_peg_snap.pegs_beg = beg;
    g_peg_snap.first_peg = first_peg;
  }

  const int desired_mode = g_cheat_peg_color.load(std::memory_order_relaxed);
  const int32_t desired_type = ModeToPegType(desired_mode);
  bool changed_any = false;

  if (desired_mode == kPegColorOff) {
    if (!g_peg_snap.orig_colors.empty()) {
      for (uint32_t it = beg; it < end; it += 4u) {
        uint32_t peg = REX_LOAD_U32(it);
        if (!IsValidHeapPtr(peg)) continue;
        if (REX_LOAD_U32(peg + 140) == 2u) continue;
        auto found = g_peg_snap.orig_colors.find(peg);
        if (found != g_peg_snap.orig_colors.end()) {
          int32_t cur = static_cast<int32_t>(REX_LOAD_U32(peg + 144));
          if (cur != found->second) {
            REX_STORE_U32(peg + 144, static_cast<uint32_t>(found->second));
            CallDirectPegFlash(caller_ctx, base, peg);
            changed_any = true;
          }
        }
      }
      g_peg_snap.orig_colors.clear();
      g_peg_snap.applied_mode = kPegColorOff;
      if (changed_any && IsValidHeapPtr(gr)) {
        PPCContext sub_ctx = caller_ctx;
        sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
        sub_ctx.r3.u64 = gr;
        __imp__sub_821CD820(sub_ctx, base);
      }
    }
    return;
  }

  for (uint32_t it = beg; it < end; it += 4u) {
    uint32_t peg = REX_LOAD_U32(it);
    if (!IsValidHeapPtr(peg)) continue;
    uint32_t st = REX_LOAD_U32(peg + 140);
    if (st == 2u) continue;
    int32_t cur = static_cast<int32_t>(REX_LOAD_U32(peg + 144));
    if (cur < 0 || cur > 3) continue;

    if (g_peg_snap.orig_colors.find(peg) == g_peg_snap.orig_colors.end()) {
      g_peg_snap.orig_colors.emplace(peg, cur);
    }
    if (cur != desired_type) {
      REX_STORE_U32(peg + 144, static_cast<uint32_t>(desired_type));
      CallDirectPegFlash(caller_ctx, base, peg);
      changed_any = true;
    }
  }

  if (changed_any || g_peg_snap.applied_mode != desired_mode) {
    g_peg_snap.applied_mode = desired_mode;
    if (IsValidHeapPtr(gr)) {
      PPCContext sub_ctx = caller_ctx;
      sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
      sub_ctx.r3.u64 = gr;
      __imp__sub_821CD820(sub_ctx, base);
      EnforceOrangePegWinGuard(gr, board, base);
    }
  }
}

void ExecuteBeatLevelInstantly(uint32_t gr, uint32_t board,
                               const PPCContext& caller_ctx, uint8_t* base) {
  int32_t state = static_cast<int32_t>(REX_LOAD_U32(gr + 1036));
  if (state < 1 || state > 5 || REX_LOAD_U8(gr + 1392) != 0) {
    SetStatusMessage("Enter a level first");
    return;
  }

  // Clear all remaining orange pegs (including any originally-orange pegs under Color Override).
  uint32_t beg = 0, end = 0;
  if (ValidateBoardPegArray(board, base, &beg, &end)) {
    for (uint32_t it = beg; it < end; it += 4u) {
      uint32_t peg = REX_LOAD_U32(it);
      if (!IsValidHeapPtr(peg)) continue;
      if (REX_LOAD_U32(peg + 140) == 2u) continue;
      int32_t cur = static_cast<int32_t>(REX_LOAD_U32(peg + 144));
      auto orig_it = g_peg_snap.orig_colors.find(peg);
      int32_t orig = (orig_it != g_peg_snap.orig_colors.end()) ? orig_it->second : cur;
      if (cur == 1 || orig == 1) {
        REX_STORE_U32(peg + 144, 1u);
        REX_STORE_U32(peg + 140, 2u);
        REX_STORE_U8(peg + 53, 1u);
      }
    }
  }

  // Ensure Trial objectives (mode == 3) do not turn into a false loss on Fever entry.
  if (REX_LOAD_U32(gr + 1396) == 3u) {
    uint32_t obj_beg = REX_LOAD_U32(gr + 924);
    uint32_t obj_end = REX_LOAD_U32(gr + 928);
    if (IsValidHeapPtr(obj_beg) && IsValidHeapPtr(obj_end) && obj_end >= obj_beg &&
        (obj_end - obj_beg) <= 32u * 8u && ((obj_end - obj_beg) % 8u) == 0u) {
      for (uint32_t it = obj_beg; it < obj_end; it += 8u) {
        uint32_t st = REX_LOAD_U32(it + 4);
        if (st == 0u) {
          REX_STORE_U32(it + 4, 1u);
        }
      }
    }
  }

  g_bypass_orange_guard.store(true, std::memory_order_relaxed);
  REX_STORE_U32(gr + 1276, 0u);
  {
    PPCContext sub_ctx = caller_ctx;
    sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
    sub_ctx.r3.u64 = gr;
    __imp__sub_821CD820(sub_ctx, base);
  }
  REX_STORE_U32(gr + 1276, 0u);
  {
    PPCContext sub_ctx = caller_ctx;
    sub_ctx.r1.u32 = caller_ctx.r1.u32 - 256u;
    sub_ctx.r3.u64 = gr;
    sub_ctx.r4.u64 = 0;
    sub_ctx.r5.u64 = 0;
    sub_ctx.r6.u64 = 0;
    __imp__sub_821CDED0(sub_ctx, base);
  }
  g_bypass_orange_guard.store(false, std::memory_order_relaxed);
  SetStatusMessage("Level Cleared!");
}

void PublishSnapshot(uint32_t gr, uint32_t board, uint8_t* base, bool in_gp) {
  LiveCheatSnapshot snap{};
  snap.in_gameplay = in_gp;
  if (IsValidHeapPtr(gr) && ValidateGameRules(gr, base, &board)) {
    snap.valid = true;
    snap.game_rules = gr;
    snap.board = board;
    snap.game_state = static_cast<int32_t>(REX_LOAD_U32(gr + 1036));
    snap.balls_remaining = static_cast<int32_t>(REX_LOAD_U32(gr + 1244));
    snap.orange_pegs_remaining = static_cast<int32_t>(REX_LOAD_U32(gr + 1276));

    uint32_t beg = 0, end = 0;
    if (ValidateBoardPegArray(board, base, &beg, &end)) {
      for (uint32_t it = beg; it < end; it += 4u) {
        uint32_t peg = REX_LOAD_U32(it);
        if (!IsValidHeapPtr(peg)) continue;
        ++snap.total_pegs;
        if (REX_LOAD_U32(peg + 140) == 2u) continue;
        if (REX_LOAD_U8(peg + 132) != 0u) continue;
        int32_t ty = static_cast<int32_t>(REX_LOAD_U32(peg + 144));
        if (ty < 0 || ty > 3) continue;
        ++snap.unhit_pegs;
        switch (ty) {
          case 0: ++snap.unhit_blue_pegs; break;
          case 1: ++snap.unhit_orange_pegs; break;
          case 2: ++snap.unhit_purple_pegs; break;
          case 3: ++snap.unhit_green_pegs; break;
          default: break;
        }
      }
    }

    uint32_t mp = FindPrimaryMasterPower(gr, board, base);
    if (IsValidHeapPtr(mp)) {
      snap.has_master_power = true;
      snap.master_power_enabled = REX_LOAD_U8(mp + 4);
      snap.master_power_state = static_cast<int32_t>(REX_LOAD_U32(mp + 16));
      snap.master_power_turns = static_cast<int32_t>(REX_LOAD_U32(mp + 40));
      snap.master_power_vtable = REX_LOAD_U32(mp + 0);
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_snapshot_mutex);
    g_live_snapshot = snap;
    if (snap.valid) {
      g_last_rules_tick_ms = NowSteadyMs();
    }
  }
}

// ---------------------------------------------------------------------------
// Automated Level 1 Verification Suite (--test_cheats)
// ---------------------------------------------------------------------------
enum class AutoTestStage {
  kIdle = 0,
  kWaitTitleAndTestMenuNoOp,
  kWaitGameplayAiming,
  kWaitPreFireChecks,
  kFireShotPulse,
  kWaitBallInFlight,
  kTestPegPurple,
  kTestPegGreen,
  kTestPegOrange,
  kTestPegBlue,
  kTestPegRestoreOff,
  kTestBeatLevel,
  kWaitExtremeFever,
  kDone,
};

struct AutoTestState {
  std::atomic<bool> armed{false};
  std::atomic<uint16_t> pad_override{0};
  std::atomic<int> pad_pulse_ticks{0};
  AutoTestStage stage = AutoTestStage::kIdle;
  uint64_t stage_entered_ms = 0;
  uint64_t armed_ms = 0;
  int32_t baseline_balls = -1;
  int32_t baseline_unhit = -1;
  int32_t baseline_orange = -1;
  int32_t baseline_purple = -1;
  int32_t baseline_green = -1;
  int32_t baseline_blue = -1;
};

static AutoTestState g_auto_test;

void FinishAutoTest(const char* summary, int code) {
  printf("[TEST-CHEATS] %s (exit=%d)\n", summary, code);
  fflush(stdout);
  rex_monitor::LogLine("TEST_CHEATS", summary);
  rex_monitor::FlushLog();
#ifdef _WIN32
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#endif
  std::_Exit(code);
}

}  // namespace

bool AnyCheatActive() {
  return g_cheat_infinite_balls.load(std::memory_order_relaxed) ||
         g_cheat_all_powerups.load(std::memory_order_relaxed) ||
         (g_cheat_peg_color.load(std::memory_order_relaxed) != kPegColorOff);
}

void ResetAllCheats() {
  g_cheat_infinite_balls.store(false, std::memory_order_relaxed);
  g_cheat_all_powerups.store(false, std::memory_order_relaxed);
  g_cheat_peg_color.store(kPegColorOff, std::memory_order_relaxed);
  g_beat_level_requested.store(false, std::memory_order_relaxed);
  SetStatusMessage("All cheats reset to OFF", 1800);
}

const char* PegColorModeName(int mode) {
  static constexpr const char* kNames[kPegColorCount] = {
      "OFF", "All Purple", "All Green", "All Orange", "All Blue"};
  return kNames[std::clamp(mode, 0, kPegColorCount - 1)];
}

void SetStatusMessage(const char* msg, int duration_ms) {
  if (!msg) return;
  std::lock_guard<std::mutex> lock(g_status_mutex);
  std::snprintf(g_status_text, sizeof(g_status_text), "%s", msg);
  g_status_until_ms = NowSteadyMs() + duration_ms;
}

bool GetStatusMessage(char* out_buf, size_t out_buf_size) {
  if (!out_buf || out_buf_size == 0) return false;
  std::lock_guard<std::mutex> lock(g_status_mutex);
  if (!g_status_text[0] || NowSteadyMs() >= g_status_until_ms) {
    out_buf[0] = '\0';
    return false;
  }
  std::snprintf(out_buf, out_buf_size, "%s", g_status_text);
  return true;
}

LiveCheatSnapshot CaptureLiveSnapshot() {
  std::lock_guard<std::mutex> lock(g_snapshot_mutex);
  LiveCheatSnapshot copy = g_live_snapshot;
  const int64_t age = NowSteadyMs() - g_last_rules_tick_ms;
  if (age > 600 || !rex_monitor::IsInGameplay()) {
    copy.in_gameplay = false;
  }
  return copy;
}

void RequestBeatLevelInstantly() {
  if (IsSuppressed()) return;
  LiveCheatSnapshot snap = CaptureLiveSnapshot();
  if (!snap.valid || !snap.in_gameplay || snap.game_state < 1 || snap.game_state > 5) {
    g_beat_level_requested.store(false, std::memory_order_relaxed);
    SetStatusMessage("Enter a level first");
    return;
  }
  g_beat_level_requested.store(true, std::memory_order_release);
}

void NotifyBoardTick(uint32_t board_obj) {
  if (IsSuppressed()) return;
  if (!rex_monitor::IsInGameplay() || !IsValidHeapPtr(board_obj)) {
    std::lock_guard<std::mutex> lock(g_snapshot_mutex);
    if ((NowSteadyMs() - g_last_rules_tick_ms) > 600) {
      g_live_snapshot = LiveCheatSnapshot{};
    }
  }
}

void ArmAutomatedTestSuite() {
  g_auto_test.armed.store(true, std::memory_order_release);
  g_auto_test.stage = AutoTestStage::kWaitTitleAndTestMenuNoOp;
  uint64_t now = static_cast<uint64_t>(NowSteadyMs());
  g_auto_test.armed_ms = now;
  g_auto_test.stage_entered_ms = now;
  printf("[TEST-CHEATS] Armed automated Level 1 verification suite\n");
  fflush(stdout);
}

bool IsAutomatedTestArmed() {
  return g_auto_test.armed.load(std::memory_order_acquire);
}

bool ConsumeTestSuitePadOverride(uint16_t* out_buttons) {
  if (!out_buttons) return false;
  int rem = g_auto_test.pad_pulse_ticks.load(std::memory_order_relaxed);
  if (rem > 0) {
    g_auto_test.pad_pulse_ticks.fetch_sub(1, std::memory_order_relaxed);
    *out_buttons = g_auto_test.pad_override.load(std::memory_order_relaxed);
    return true;
  }
  return false;
}

void TickAutomatedTestSuite(uint64_t now_ms) {
  if (!g_auto_test.armed.load(std::memory_order_acquire)) return;
  if (g_auto_test.armed_ms != 0 && (now_ms - g_auto_test.armed_ms) > 90000ull) {
    FinishAutoTest("FAILED: 90s suite timeout", 1);
  }

  LiveCheatSnapshot snap = CaptureLiveSnapshot();
  auto enter_stage = [&](AutoTestStage next) {
    g_auto_test.stage = next;
    g_auto_test.stage_entered_ms = now_ms;
  };
  const uint64_t elapsed = now_ms - g_auto_test.stage_entered_ms;

  switch (g_auto_test.stage) {
    case AutoTestStage::kIdle:
      break;

    case AutoTestStage::kWaitTitleAndTestMenuNoOp: {
      RexScreenId sid = rex_monitor::GetCurrentScreenId();
      if (sid == SCREEN_TITLE && !snap.in_gameplay && elapsed >= 150) {
        RequestBeatLevelInstantly();
        char st[96]{};
        if (!GetStatusMessage(st, sizeof(st)) ||
            std::strcmp(st, "Enter a level first") != 0) {
          FinishAutoTest("FAILED: Menu BeatLevel did not produce 'Enter a level first'", 1);
        }
        printf("[TEST-CHEATS] Menu BeatLevelInstantly safe no-op PASS (status='%s')\n", st);
        fflush(stdout);
        enter_stage(AutoTestStage::kWaitGameplayAiming);
      }
      break;
    }

    case AutoTestStage::kWaitGameplayAiming: {
      if (snap.valid && snap.in_gameplay && snap.game_state == 1 && snap.unhit_pegs > 10 &&
          snap.balls_remaining > 0) {
        g_auto_test.baseline_balls = snap.balls_remaining;
        g_auto_test.baseline_unhit = snap.unhit_pegs;
        g_auto_test.baseline_orange = snap.unhit_orange_pegs;
        g_auto_test.baseline_purple = snap.unhit_purple_pegs;
        g_auto_test.baseline_green = snap.unhit_green_pegs;
        g_auto_test.baseline_blue = snap.unhit_blue_pegs;
        printf("[TEST-CHEATS] Entered Level 1 Aiming: balls=%d total=%d unhit=%d (O=%d P=%d G=%d B=%d) has_mp=%d mp_en=%u mp_st=%d vt=0x%08X\n",
               snap.balls_remaining, snap.total_pegs, snap.unhit_pegs,
               snap.unhit_orange_pegs, snap.unhit_purple_pegs, snap.unhit_green_pegs,
               snap.unhit_blue_pegs, snap.has_master_power ? 1 : 0,
               snap.master_power_enabled, snap.master_power_state, snap.master_power_vtable);
        fflush(stdout);

        g_cheat_infinite_balls.store(true, std::memory_order_relaxed);
        g_cheat_all_powerups.store(true, std::memory_order_relaxed);
        enter_stage(AutoTestStage::kWaitPreFireChecks);
      }
      break;
    }

    case AutoTestStage::kWaitPreFireChecks: {
      if (elapsed < 120) break;
      if (!snap.valid || !snap.in_gameplay) {
        FinishAutoTest("FAILED: Lost gameplay during PreFireChecks", 1);
      }
      if (snap.has_master_power && snap.master_power_enabled != 0) {
        const bool windy_active =
            peggle2::mm::IsPurplePegsVtable(snap.master_power_vtable) && snap.master_power_state == 2;
        if (!windy_active && (snap.master_power_state != 3 || snap.master_power_turns < 1)) {
          FinishAutoTest("FAILED: All Power-Up Balls did not activate MasterPower on Shot 1", 1);
        }
        printf("[TEST-CHEATS] All Power-Up Balls Shot-1 arm PASS (state=%d turns=%d vt=0x%08X)\n",
               snap.master_power_state, snap.master_power_turns, snap.master_power_vtable);
      } else {
        printf("[TEST-CHEATS] All Power-Up Balls safe no-op on level without unlocked power PASS\n");
      }
      fflush(stdout);
      // Fire Shot 1 via XInput A pulse
      g_auto_test.pad_override.store(0x1000, std::memory_order_relaxed);
      g_auto_test.pad_pulse_ticks.store(6, std::memory_order_relaxed);
      enter_stage(AutoTestStage::kFireShotPulse);
      break;
    }

    case AutoTestStage::kFireShotPulse: {
      if (snap.game_state == 2) {
        if (snap.balls_remaining != g_auto_test.baseline_balls) {
          char buf[128];
          std::snprintf(buf, sizeof(buf),
                        "FAILED: Infinite Balls dropped from %d to %d on shot fire",
                        g_auto_test.baseline_balls, snap.balls_remaining);
          FinishAutoTest(buf, 1);
        }
        printf("[TEST-CHEATS] Infinite Balls Shot-1 fire PASS (balls stayed %d -> %d)\n",
               g_auto_test.baseline_balls, snap.balls_remaining);
        fflush(stdout);
        enter_stage(AutoTestStage::kWaitBallInFlight);
      } else if (elapsed > 1500) {
        // Retry A pulse once in case gun was still loading on exact boundary
        g_auto_test.pad_override.store(0x1000, std::memory_order_relaxed);
        g_auto_test.pad_pulse_ticks.store(6, std::memory_order_relaxed);
        g_auto_test.stage_entered_ms = now_ms;
      }
      break;
    }

    case AutoTestStage::kWaitBallInFlight: {
      // Wait for return to Aiming (1) or SpeedUp (4/5), or fail cleanly if hung
      if (snap.game_state == 1 && elapsed > 300) {
        if (snap.balls_remaining < g_auto_test.baseline_balls) {
          FinishAutoTest("FAILED: Infinite Balls dropped after turn completed", 1);
        }
        const bool windy_active_2 =
            peggle2::mm::IsPurplePegsVtable(snap.master_power_vtable) && snap.master_power_state == 2;
        if (snap.has_master_power && snap.master_power_enabled != 0 && !windy_active_2 &&
            (snap.master_power_state != 3 || snap.master_power_turns < 1)) {
          FinishAutoTest("FAILED: All Power-Up Balls did not re-arm on Shot 2", 1);
        }
        // Snapshot post-shot peg counts before testing Peg Color Override!
        g_auto_test.baseline_unhit = snap.unhit_pegs;
        g_auto_test.baseline_orange = snap.unhit_orange_pegs;
        g_auto_test.baseline_purple = snap.unhit_purple_pegs;
        g_auto_test.baseline_green = snap.unhit_green_pegs;
        g_auto_test.baseline_blue = snap.unhit_blue_pegs;
        g_cheat_peg_color.store(kPegColorPurple, std::memory_order_relaxed);
        enter_stage(AutoTestStage::kTestPegPurple);
      } else if (elapsed > 20000) {
        FinishAutoTest("FAILED: Timeout waiting for Shot 1 ball to land", 1);
      }
      break;
    }

    case AutoTestStage::kTestPegPurple: {
      if (elapsed < 120) break;
      if (snap.game_state != 1) FinishAutoTest("FAILED: Premature win/exit during All Purple", 1);
      if (snap.unhit_purple_pegs != snap.unhit_pegs || snap.orange_pegs_remaining < 1) {
        FinishAutoTest("FAILED: All Purple override or 0-orange guard failed", 1);
      }
      printf("[TEST-CHEATS] Peg Override All Purple PASS (purple=%d/%d orange_rem=%d state=%d)\n",
             snap.unhit_purple_pegs, snap.unhit_pegs, snap.orange_pegs_remaining, snap.game_state);
      fflush(stdout);
      g_cheat_peg_color.store(kPegColorGreen, std::memory_order_relaxed);
      enter_stage(AutoTestStage::kTestPegGreen);
      break;
    }

    case AutoTestStage::kTestPegGreen: {
      if (elapsed < 120) break;
      if (snap.game_state != 1) FinishAutoTest("FAILED: Premature win/exit during All Green", 1);
      if (snap.unhit_green_pegs != snap.unhit_pegs || snap.orange_pegs_remaining < 1) {
        FinishAutoTest("FAILED: All Green override or 0-orange guard failed", 1);
      }
      printf("[TEST-CHEATS] Peg Override All Green PASS (green=%d/%d orange_rem=%d state=%d)\n",
             snap.unhit_green_pegs, snap.unhit_pegs, snap.orange_pegs_remaining, snap.game_state);
      fflush(stdout);
      g_cheat_peg_color.store(kPegColorOrange, std::memory_order_relaxed);
      enter_stage(AutoTestStage::kTestPegOrange);
      break;
    }

    case AutoTestStage::kTestPegOrange: {
      if (elapsed < 120) break;
      if (snap.game_state != 1) FinishAutoTest("FAILED: Premature win/exit during All Orange", 1);
      if (snap.unhit_orange_pegs != snap.unhit_pegs || snap.orange_pegs_remaining != snap.unhit_pegs) {
        FinishAutoTest("FAILED: All Orange override or orange_pegs_remaining mismatch", 1);
      }
      printf("[TEST-CHEATS] Peg Override All Orange PASS (orange=%d/%d orange_rem=%d)\n",
             snap.unhit_orange_pegs, snap.unhit_pegs, snap.orange_pegs_remaining);
      fflush(stdout);
      g_cheat_peg_color.store(kPegColorBlue, std::memory_order_relaxed);
      enter_stage(AutoTestStage::kTestPegBlue);
      break;
    }

    case AutoTestStage::kTestPegBlue: {
      if (elapsed < 120) break;
      if (snap.game_state != 1) FinishAutoTest("FAILED: Premature win/exit during All Blue", 1);
      if (snap.unhit_blue_pegs != snap.unhit_pegs || snap.orange_pegs_remaining < 1) {
        FinishAutoTest("FAILED: All Blue override or 0-orange guard failed", 1);
      }
      printf("[TEST-CHEATS] Peg Override All Blue PASS (blue=%d/%d orange_rem=%d state=%d)\n",
             snap.unhit_blue_pegs, snap.unhit_pegs, snap.orange_pegs_remaining, snap.game_state);
      fflush(stdout);
      g_cheat_peg_color.store(kPegColorOff, std::memory_order_relaxed);
      enter_stage(AutoTestStage::kTestPegRestoreOff);
      break;
    }

    case AutoTestStage::kTestPegRestoreOff: {
      if (elapsed < 150) break;
      if (snap.game_state != 1) FinishAutoTest("FAILED: Unexpected state leaving Peg Override", 1);
      if (snap.unhit_orange_pegs != g_auto_test.baseline_orange ||
          snap.unhit_purple_pegs != g_auto_test.baseline_purple ||
          snap.unhit_green_pegs != g_auto_test.baseline_green ||
          snap.unhit_blue_pegs != g_auto_test.baseline_blue ||
          snap.orange_pegs_remaining != g_auto_test.baseline_orange) {
        FinishAutoTest("FAILED: Switching Peg Override back to OFF did not restore colors cleanly", 1);
      }
      printf("[TEST-CHEATS] Peg Override OFF restore PASS (O=%d P=%d G=%d B=%d orange_rem=%d)\n",
             snap.unhit_orange_pegs, snap.unhit_purple_pegs, snap.unhit_green_pegs,
             snap.unhit_blue_pegs, snap.orange_pegs_remaining);
      fflush(stdout);
      enter_stage(AutoTestStage::kTestBeatLevel);
      break;
    }

    case AutoTestStage::kTestBeatLevel: {
      RequestBeatLevelInstantly();
      enter_stage(AutoTestStage::kWaitExtremeFever);
      break;
    }

    case AutoTestStage::kWaitExtremeFever: {
      if (snap.game_state >= 6) {
        char st1[96]{};
        GetStatusMessage(st1, sizeof(st1));
        // Also verify triggering BeatLevelInstantly DURING Extreme Fever safely no-ops
        RequestBeatLevelInstantly();
        char st2[96]{};
        GetStatusMessage(st2, sizeof(st2));
        if (std::strcmp(st2, "Enter a level first") != 0) {
          FinishAutoTest("FAILED: BeatLevel during Extreme Fever did not no-op safely", 1);
        }
        printf("[TEST-CHEATS] Beat Level Instantly PASS (entered game_state=%d toast='%s', Fever noop='%s')\n",
               snap.game_state, st1, st2);
        fflush(stdout);
        ResetAllCheats();
        FinishAutoTest("ALL 4 CHEATS VERIFIED CLEANLY IN LEVEL 1", 0);
      } else if (elapsed > 5000) {
        FinishAutoTest("FAILED: Beat Level Instantly did not enter Extreme Fever within 5s", 1);
      }
      break;
    }

    case AutoTestStage::kDone:
      break;
  }
}

}  // namespace peggle2::cheats

// ---------------------------------------------------------------------------
// Guest Function Overrides
// ---------------------------------------------------------------------------
using namespace peggle2::cheats;

extern "C" REX_FUNC(sub_821D1140) {
  REX_FUNC_PROLOGUE();
  const uint32_t gr = ctx.r3.u32;
  uint32_t board = 0;
  const bool valid_gr = ValidateGameRules(gr, base, &board);
  const bool in_gp = rex_monitor::IsInGameplay();

  if (!IsSuppressed() && valid_gr && in_gp) {
    if (g_beat_level_requested.exchange(false, std::memory_order_acq_rel)) {
      ExecuteBeatLevelInstantly(gr, board, ctx, base);
    }
    if (g_cheat_infinite_balls.load(std::memory_order_relaxed)) {
      SyncInfiniteBallsOnRules(gr, base, true);
    }
    SyncPegColorOverride(gr, board, ctx, base);
    if (g_cheat_all_powerups.load(std::memory_order_relaxed)) {
      EnsureMasterPowerReady(gr, board, ctx, base, true);
    }
    EnforceOrangePegWinGuard(gr, board, base);
  } else if (!in_gp && !g_peg_snap.orig_colors.empty()) {
    g_peg_snap.Clear();
  }

  __imp__sub_821D1140(ctx, base);

  if (!IsSuppressed() && ValidateGameRules(gr, base, &board) && rex_monitor::IsInGameplay()) {
    EnforceOrangePegWinGuard(gr, board, base);
    PublishSnapshot(gr, board, base, true);
  } else {
    PublishSnapshot(0, 0, base, false);
  }
}

extern "C" REX_FUNC(sub_821CBFC0) {
  REX_FUNC_PROLOGUE();
  const uint32_t gr = ctx.r3.u32;
  uint32_t board = 0;
  const bool valid = !IsSuppressed() && ValidateGameRules(gr, base, &board) && rex_monitor::IsInGameplay();

  int32_t prev_balls = -1;
  uint32_t hud_wgt = 0;
  int32_t prev_hud_balls = -1;
  const bool inf_balls = valid && g_cheat_infinite_balls.load(std::memory_order_relaxed);
  const bool all_powers = valid && g_cheat_all_powerups.load(std::memory_order_relaxed);

  if (inf_balls) {
    prev_balls = static_cast<int32_t>(REX_LOAD_U32(gr + 1244));
    uint32_t hud_ctrl = REX_LOAD_U32(gr + 1408);
    hud_wgt = IsValidHeapPtr(hud_ctrl) ? REX_LOAD_U32(hud_ctrl + 40) : 0;
    if (IsValidHeapPtr(hud_wgt)) {
      prev_hud_balls = static_cast<int32_t>(REX_LOAD_U32(hud_wgt + 28));
    }
  }
  if (all_powers) {
    EnsureMasterPowerReady(gr, board, ctx, base, true);
  }

  __imp__sub_821CBFC0(ctx, base);

  if (inf_balls) {
    int32_t target_balls = (std::max)(prev_balls, 1);
    REX_STORE_U32(gr + 1244, static_cast<uint32_t>(target_balls));
    if (IsValidHeapPtr(hud_wgt) && prev_hud_balls >= 0) {
      REX_STORE_U32(hud_wgt + 28, static_cast<uint32_t>((std::max)(prev_hud_balls, 1)));
    }
  }
}

extern "C" REX_FUNC(sub_821CD820) {
  REX_FUNC_PROLOGUE();
  const uint32_t gr = ctx.r3.u32;
  __imp__sub_821CD820(ctx, base);
  uint32_t board = 0;
  if (!IsSuppressed() && ValidateGameRules(gr, base, &board) && rex_monitor::IsInGameplay()) {
    EnforceOrangePegWinGuard(gr, board, base);
  }
}

extern "C" REX_FUNC(sub_821CDDF8) {
  REX_FUNC_PROLOGUE();
  const uint32_t gr = ctx.r3.u32;
  uint32_t board = 0;
  if (!IsSuppressed() && ValidateGameRules(gr, base, &board) && rex_monitor::IsInGameplay()) {
    EnforceOrangePegWinGuard(gr, board, base);
  }
  __imp__sub_821CDDF8(ctx, base);
}

extern "C" REX_FUNC(sub_821D0898) {
  REX_FUNC_PROLOGUE();
  const uint32_t gr = ctx.r3.u32;
  uint32_t board = 0;
  if (!IsSuppressed() && ValidateGameRules(gr, base, &board) && rex_monitor::IsInGameplay()) {
    EnforceOrangePegWinGuard(gr, board, base);
    if (g_cheat_infinite_balls.load(std::memory_order_relaxed)) {
      SyncInfiniteBallsOnRules(gr, base, true);
    }
  }
  __imp__sub_821D0898(ctx, base);
}
