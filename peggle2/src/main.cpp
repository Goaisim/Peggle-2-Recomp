// peggle2 - ReXGlue Recompiled Project

#include "generated/default/peggle2_init.h"
#include "peggle2_build_sha.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <rex/platform.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/presenter.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <dbghelp.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#else
#include <cstdlib>
#include <ctime>
#include <unistd.h>
#if !REX_PLATFORM_IOS
#include <sys/types.h>
#include <sys/wait.h>
#endif
#if defined(__APPLE__)
#include <mach/mach_time.h>
#endif
#endif
#include "background_qos.h"

#if REX_PLATFORM_IOS
#include "../ios/ios_bridge.h"
#include <rex/audio/audio_system.h>
#include <rex/input/input_system.h>
#endif

#include <rex/graphics/graphics_system.h>
#include <rex/graphics/host_texture_override.h>
#include <rex/runtime.h>

#include "peggle2_app.h"
#include "cheats.h"
#include "crash_logger.h"
#include "hd_texture_pack.h"
#include "magical_masters.h"
#include "native_preview_overlay.h"
#include "native_renderer.h"
#include "rex_engine_monitor.h"
#include <rex/cvar.h>
#include <rex/system/flags.h>
#include <rex/system/kernel_state.h>

REXCVAR_DEFINE_STRING(record_input, "", "Input",
                      "Path to record guest input ticks (.rec)");
REXCVAR_DEFINE_STRING(replay_input, "", "Input",
                      "Path to replay guest input ticks (.rec)");
REXCVAR_DEFINE_BOOL(locate_game, false, "Paths",
                    "Force Locate Game Data / ISO prompt on startup");
REXCVAR_DEFINE_STRING(game, "", "Paths",
                      "Explicit path to Peggle 2 folder, .iso, XBLA container, or Default.xex");
REXCVAR_DEFINE_STRING(game_path, "", "Paths",
                      "Saved path to Peggle 2 game source in peggle2.toml");
REXCVAR_DEFINE_BOOL(test_colliders, false, "Debug",
                    "Run 2D UI collider self-checks and exit");
#if !REX_PLATFORM_IOS
REXCVAR_DEFINE_STRING(renderer, "native", "Graphics",
                      "Renderer backend: native (SDL_GPU) or xenos");
#endif

// ---------------------------------------------------------------------------
// Framerate & Setting Presets
// ---------------------------------------------------------------------------
enum TargetFpsOption {
  kFps30 = 0,
  kFps60 = 1,
  kFps72 = 2,
  kFps120 = 3,
  kFps144 = 4,
  kFpsUncapped = 5,
  kFps40 = 6,
  kFpsCount = 7,
};

enum VSyncOption {
  kVSyncOff = 0, // Off (Host Pacer)
  kVSyncOn = 1,  // On (Swapchain)
  kVSyncCount = 2,
};

enum FpsLimiterOption {
  kLimiterMatchTargetHz = 0, // Match Target Hz (Default)
  kLimiterUncapped = 1,      // Uncapped Present
  kLimiterCount = 2,
};

enum ResScaleOption {
  kRes180p = 0,    // 0.25x (180p)
  kRes360p = 1,    // 0.5x (360p)
  kRes540p = 2,    // 0.75x (540p)
  kRes720p = 3,    // 1.0x (720p)
  kRes1080p = 4,   // 1.5x (1080p)
  kRes1440p = 5,   // 2.0x (1440p)
  kRes4K = 6,      // 3.0x (4K)
#if !REX_PLATFORM_IOS
  kResWindowMatched = 7,  // Match host window physical dimensions
  kResCount = 8,
#else
  kResCount = 7,
#endif
};

enum TexUpscaleOption {
  kTexOriginal = 0,    // Bilinear (Original 720p)
  kTexAniso = 1,       // Bicubic (CAS + Sharpen)
#if REX_PLATFORM_IOS
  kTexOverride = 2,    // Point (Nearest)
  kTexCount = 3,
#else
  kTexFsr = 2,         // AMD FSR 1.0 (EASU + RCAS)
  kTexOverride = 3,    // Point (Nearest)
  kTexCount = 4,
#endif
};

enum TelemetryHudOption {
  kHudVisible = 0,
  kHudMinimal = 1,
  kHudHidden = 2,
  kHudCount = 3,
};

enum AudioSyncOption {
  kAudioNormal = 0,
  kAudioSafe = 1,
  kAudioCount = 2,
};

enum InputStyleOption {
  kInputPcMouse = 0,        // PC Mouse (Hover + Click)
  kInputMobileTouch = 1,    // Mobile Touch Sim (Drag Aim + Tap Release)
  kInputControllerOnly = 2, // Controller / Keyboard Only
  kInputStyleCount = 3,
};

enum UiCollidersOption {
  kCollidersOff = 0,
  kCollidersOn = 1,
  kCollidersCount = 2,
};

enum MouseSensOption {
  kSensLow = 0,
  kSensMedium = 1,
  kSensHigh = 2,
  kSensVeryHigh = 3,
  kSensCount = 4,
};

enum MouseSwapOption {
  kSwapAuto = 0,    // Windows setting (SM_SWAPBUTTON)
  kSwapNormal = 1,  // Normal (Left=Primary/Fire, Right=Secondary/Power)
  kSwapSwapped = 2, // Swapped (Right=Primary/Fire, Left=Secondary/Power)
  kSwapCount = 3,
};

enum MouseAimModeOption {
  kAimGuestTurretLock = 0, // 0: Guest Turret Lock (1:1 Direct Angle)
  kAimStickServo = 1,      // 1: Closed-Loop Stick Servo (Real Guest RAM Feedback)
  kAimMouseDelta = 2,      // 2: 1:1 Mouse Delta (Velocity + Auto Slow-Aim)
  kAimTouchSlingshot = 3,  // 3: Mobile Touch Slingshot (Drag to Aim, Release to Fire)
  kAimModeCount = 4,
};

enum MenuModeOption {
  kMenuClickToTarget = 0,   // 0: Click-to-Target Hitboxes (No Hover Jumping)
  kMenuDirectHover = 1,     // 1: Hover + Click (Direct Focus Step)
  kMenuHoverDebounced = 2,  // 2: Hover Auto-Step (90ms Dwell)
  kMenuWheelFlickClick = 3, // 3: Wheel / Flick Step + Click Anywhere
  kMenuModeCount = 4,
};

struct FpsPresetInfo {
  const char* name;
  uint32_t hz;
  std::chrono::nanoseconds interval;
  float dt_sec;
  float dt_ms;
};

static const FpsPresetInfo kFpsPresets[kFpsCount] = {
  { "30 Hz",    30, std::chrono::nanoseconds(33333333), 1.0f / 60.0f, 16.666666f },
  { "60 Hz",    60, std::chrono::nanoseconds(16666667), 1.0f / 60.0f, 16.666666f },
  { "72 Hz",    72, std::chrono::nanoseconds(13888889), 1.0f / 60.0f, 16.666666f },
  { "120 Hz",  120, std::chrono::nanoseconds(8333333),  1.0f / 60.0f, 16.666666f },
  { "144 Hz",  144, std::chrono::nanoseconds(6944444),  1.0f / 60.0f, 16.666666f },
  { "Uncapped",  0, std::chrono::nanoseconds(0),        1.0f / 60.0f, 16.666666f },
  { "40 Hz",    40, std::chrono::nanoseconds(25000000), 1.0f / 60.0f, 16.666666f },
};

#if REX_PLATFORM_IOS
static constexpr int kFpsCycleOrder[] = {
  kFps30, kFps40, kFps60,
};
#else
static constexpr int kFpsCycleOrder[] = {
  kFps40, kFps60, kFps72, kFps120, kFps144, kFpsUncapped,
};
#endif

static int StepFpsPresetIndex(int cur, int dir) {
  constexpr int n = int(sizeof(kFpsCycleOrder) / sizeof(kFpsCycleOrder[0]));
  int pos = 1;  // Default to 60 Hz if currently on legacy kFps30
  for (int i = 0; i < n; ++i) {
    if (kFpsCycleOrder[i] == cur) {
      pos = i;
      break;
    }
  }
  return kFpsCycleOrder[(pos + (dir >= 0 ? 1 : -1) + n) % n];
}

static int TargetFpsIndexFromHz(int32_t hz) {
  switch (hz) {
    case 40: return kFps40;
    case 60: return kFps60;
#if REX_PLATFORM_IOS
    case 30: return kFps30;
    case 72:
    case 120:
    case 144:
    case 0: return kFps60;
#else
    case 72: return kFps72;
    case 120: return kFps120;
    case 144: return kFps144;
    case 0: return kFpsUncapped;
#endif
    default: return -1;
  }
}

enum EdramModeOption {
  kEdramAuto = 0,  // Auto (RTV/FBO on iGPU)
  kEdramRtv = 1,   // RTV / FBO
  kEdramRov = 2,   // ROV / FSI
  kEdramCount = 3,
};

#if !REX_PLATFORM_IOS
enum GraphicsApiOption {
  kApiD3D12 = 0,
  kApiVulkan = 1,
  kApiCount = 2,
};

struct FsrSharpPreset {
  float reduction;
  const char* label;
};

static constexpr FsrSharpPreset kFsrSharpPresets[] = {
  { 0.00f, "0.00 (Max Sharp)" },
  { 0.20f, "0.20 (Default)" },
  { 0.40f, "0.40" },
  { 0.60f, "0.60" },
  { 0.80f, "0.80" },
  { 1.00f, "1.00 (Mild)" },
  { 1.25f, "1.25" },
  { 1.50f, "1.50" },
  { 2.00f, "2.00 (Soft)" },
};
constexpr int kFsrSharpCount = int(sizeof(kFsrSharpPresets) / sizeof(kFsrSharpPresets[0]));
constexpr int kDefaultFsrSharpIdx = 1; // 0.20 stops
#endif

enum TouchControlsOption {
  kTouchControlsShow = 0,
  kTouchControlsHide = 1,
  kTouchControlsCount = 2,
};

#if REX_PLATFORM_IOS
constexpr int kDefaultTargetFpsIdx = kFps60;
constexpr int kDefaultVSync = kVSyncOn;
constexpr int kDefaultTexFilter = kTexOriginal;  // Original 720p bilinear on iOS (no 2x CPU/CAS cost).
constexpr int kDefaultInputStyle = kInputMobileTouch;
constexpr int kDefaultMouseAim = kAimTouchSlingshot;
#else
constexpr int kDefaultTargetFpsIdx = kFps60;
constexpr int kDefaultVSync = kVSyncOff;
constexpr int kDefaultTexFilter = kTexFsr;
constexpr int kDefaultInputStyle = kInputPcMouse;
constexpr int kDefaultMouseAim = kAimGuestTurretLock;
#endif

// Global Interactive Settings State
static std::atomic<int> g_target_fps_index{kDefaultTargetFpsIdx}; // Default: 60 Hz
static std::atomic<int> g_power_mode{0};
static std::atomic<int> g_opt_vsync{kDefaultVSync};     // Default: Off (Host Pacer) / On (VSync) on iOS
static std::atomic<int> g_opt_limiter{kLimiterMatchTargetHz}; // Default: Match Target Hz
static std::atomic<int> g_opt_res{kRes720p};        // Default: 1.0x (720p)
static std::atomic<int> g_opt_tex{kDefaultTexFilter}; // Default: FSR 1.0 (Original 720p on iOS)
static std::atomic<int> g_opt_hud{kHudVisible};     // Default: Visible
static std::atomic<int> g_opt_audio{kAudioSafe};    // Default: Safe
static std::atomic<int> g_opt_input_style{kDefaultInputStyle};   // Default: PC Mouse / iOS Touch
static std::atomic<int> g_opt_ui_colliders{kCollidersOff};  // Default: Off
static std::atomic<int> g_opt_mouse_aim{kDefaultMouseAim}; // Default: Turret Lock / iOS Slingshot
static std::atomic<int> g_opt_menu_mode{kMenuClickToTarget};  // Default: Click-to-Target Hitboxes
static std::atomic<int> g_opt_sens{kSensMedium};            // Default: Medium
static std::atomic<int> g_opt_mouse_swap{kSwapAuto};        // Default: Auto (Windows SM_SWAPBUTTON)
static std::atomic<int> g_opt_touch_controls{kTouchControlsShow};  // Show corner A/B/Start strip
#if REX_PLATFORM_IOS
static std::atomic<int> g_opt_renderer{peggle2::native_renderer::kRendererXenos};
static std::atomic<int> g_ios_effective_res{kRes720p};
static std::atomic<int> g_opt_low_power_scale{1};  // Auto 0.75x in Low Power Mode / Serious thermal
#else
static std::atomic<int> g_opt_edram_mode{kEdramAuto};  // Auto (RTV/FBO on iGPU) / RTV / ROV
static std::atomic<int> g_opt_graphics_api{kApiD3D12}; // D3D12 / Vulkan (Restart Required)
static std::atomic<int> g_opt_fsr_sharp{kDefaultFsrSharpIdx}; // 0.20 stops default
static std::atomic<int> g_opt_renderer{peggle2::native_renderer::kRendererNative}; // 0=Native, 1=Xenos
static peggle2::native_renderer::NativePreviewOverlay* g_native_preview_overlay = nullptr;
static rex::ui::Window* g_desktop_window = nullptr;
#endif
static std::atomic<int> g_opt_art_pack{0};           // 0 = PS4 1080p HD, 1 = Xbox 360 Original
static std::atomic<int> g_opt_magical_masters{0};    // 0 = Auto (ON), 1 = OFF (Vanilla 360)
static std::atomic<bool> g_mm_overlay_found{false};
// Game source resolved in OnConfigurePaths (runs before OnPreSetup; g_active_game_source is set later).
static std::filesystem::path g_configured_game_root;
static std::filesystem::path g_active_game_source;

static std::atomic<bool> g_menu_open{false};
static std::atomic<bool> g_cheats_submenu_open{false};
static std::atomic<int> g_selected_menu_item{0};
static std::atomic<int> g_selected_cheat_item{0};
#if REX_PLATFORM_IOS
constexpr int kMenuIdxRenderer = 15;
constexpr int kMenuIdxArtPack = 16;
constexpr int kMenuIdxMagicalMasters = 17;
constexpr int kMenuItemCount = 19;
#else
constexpr int kMenuIdxRenderer = 17;
constexpr int kMenuIdxArtPack = 18;
constexpr int kMenuIdxMagicalMasters = 19;
constexpr int kMenuItemCount = 21;
#endif
constexpr int kMenuIdxInstallMm = kMenuItemCount;
constexpr int kMenuIdxCheats = kMenuItemCount + 1;
constexpr int kMainMenuRowCount = kMenuItemCount + 2;  // +1 Installer, +1 "Cheats (Beta) >"
static std::mutex g_mm_status_mutex;
static std::string g_mm_installer_status;
static std::filesystem::path GetExeDirectory();
static std::filesystem::path GetRecompLauncherDataDir();

static void SetMmInstallerStatus(const std::string& msg) {
  std::lock_guard<std::mutex> lock(g_mm_status_mutex);
  g_mm_installer_status = msg;
}

static std::string GetMmInstallerStatus() {
  std::lock_guard<std::mutex> lock(g_mm_status_mutex);
  return g_mm_installer_status;
}

static void LaunchMagicalMastersInstaller() {
#if REX_PLATFORM_IOS
  g_menu_open.store(false, std::memory_order_relaxed);
  rex_ios_present_magical_masters_importer([](bool imported, const std::string& msg) {
    SetMmInstallerStatus(imported ? msg : "");
  });
#else
  std::filesystem::path x360_src = !g_active_game_source.empty()
      ? g_active_game_source
      : g_configured_game_root;
  std::error_code ec;
  std::filesystem::path out_dir;
  if (!x360_src.empty()) {
    out_dir = std::filesystem::is_directory(x360_src, ec) ? x360_src : x360_src.parent_path();
  }

  std::vector<std::filesystem::path> search_dirs;
  auto push_parents = [&](std::filesystem::path base) {
    for (int depth = 0; depth < 6 && !base.empty(); ++depth) {
      search_dirs.push_back(base);
      auto parent = base.parent_path();
      if (parent == base) break;
      base = parent;
    }
  };
  push_parents(GetExeDirectory());
  push_parents(std::filesystem::current_path(ec));
  if (auto rl = GetRecompLauncherDataDir(); !rl.empty()) search_dirs.push_back(rl);

  auto find_rel = [&](const std::filesystem::path& rel) -> std::filesystem::path {
    for (const auto& dir : search_dirs) {
      std::filesystem::path cand = dir / rel;
      if (std::filesystem::is_regular_file(cand, ec)) {
        return std::filesystem::weakly_canonical(cand, ec);
      }
    }
    return {};
  };

  const std::filesystem::path gui_py =
      find_rel(std::filesystem::path("tools") / "magical_masters" / "installer_gui.py");
#ifdef _WIN32
  const std::filesystem::path launcher = find_rel("Install_Magical_Masters.bat");
  std::wstring params;
  if (!x360_src.empty()) {
    params += L"--x360 \"" + x360_src.wstring() + L"\"";
  }
  if (!out_dir.empty()) {
    if (!params.empty()) params += L" ";
    params += L"--out \"" + out_dir.wstring() + L"\"";
  }
  if (!launcher.empty()) {
    HINSTANCE res = ShellExecuteW(nullptr, L"open", launcher.c_str(),
                                  params.empty() ? nullptr : params.c_str(),
                                  launcher.parent_path().c_str(), SW_SHOWNORMAL);
    SetMmInstallerStatus(reinterpret_cast<intptr_t>(res) > 32
                             ? "Opened Magical Masters Installer"
                             : "Failed to launch Install_Magical_Masters.bat");
  } else if (!gui_py.empty()) {
    std::wstring py_args = L"\"" + gui_py.wstring() + L"\"" +
                           (params.empty() ? L"" : (L" " + params));
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"python", py_args.c_str(),
                                  gui_py.parent_path().c_str(), SW_SHOWNORMAL);
    SetMmInstallerStatus(reinterpret_cast<intptr_t>(res) > 32
                             ? "Opened Magical Masters Installer"
                             : "Python 3 not found for installer_gui.py");
  } else {
    SetMmInstallerStatus("Missing Install_Magical_Masters.bat / tools/magical_masters");
  }
#elif defined(__linux__)
  const std::filesystem::path launcher = find_rel("Install_Magical_Masters.sh");
  const std::string sh_str = launcher.string();
  const std::string py_str = gui_py.string();
  const std::string x360_str = x360_src.string();
  const std::string out_str = out_dir.string();
  const std::string fallback_dir = (!launcher.empty() ? launcher.parent_path() : GetExeDirectory()).string();
  if (sh_str.empty() && py_str.empty()) {
    SetMmInstallerStatus("Missing Install_Magical_Masters.sh / tools/magical_masters");
    return;
  }
  pid_t pid = fork();
  if (pid == 0) {
    setsid();
    pid_t grand = fork();
    if (grand == 0) {
      std::vector<const char*> argv;
      if (!sh_str.empty()) {
        argv.push_back("/bin/sh");
        argv.push_back(sh_str.c_str());
      } else {
        argv.push_back("python3");
        argv.push_back(py_str.c_str());
      }
      if (!x360_str.empty()) {
        argv.push_back("--x360");
        argv.push_back(x360_str.c_str());
      }
      if (!out_str.empty()) {
        argv.push_back("--out");
        argv.push_back(out_str.c_str());
      }
      argv.push_back(nullptr);
      execvp(argv[0], const_cast<char* const*>(argv.data()));
      execlp("xdg-open", "xdg-open", fallback_dir.c_str(), nullptr);
      _exit(127);
    }
    _exit(0);
  }
  if (pid > 0) {
    int st = 0;
    (void)waitpid(pid, &st, 0);
    SetMmInstallerStatus("Opened Magical Masters Installer");
  } else {
    SetMmInstallerStatus("Failed to fork installer process");
  }
#else
  (void)gui_py;
  SetMmInstallerStatus("Run Install_Magical_Masters script from the game folder");
#endif
#endif
}
constexpr int kCheatMenuItemCount = 6;  // 0..3 cheats, 4=Reset All, 5=Back

// Corner touch strip (A / B / Start) + HUD toggle exclusion rect state shared with XInput hook.
static std::atomic<uint16_t> g_ios_corner_held_mask{0};
static std::atomic<uint16_t> g_ios_corner_latch_mask{0};
struct MobileUiExcludeRect {
  std::atomic<bool> active{false};
  std::atomic<float> u0{0.0f}, v0{0.0f}, u1{0.0f}, v1{0.0f};
};
static MobileUiExcludeRect g_ios_hud_toggle_rect;
static MobileUiExcludeRect g_ios_corner_strip_rect;

static void UpdateMobileExcludeRect(MobileUiExcludeRect& dst, bool active,
                                    float x0, float y0, float x1, float y1,
                                    float vp_x, float vp_y, float vp_w, float vp_h) {
  if (!active || vp_w <= 1.0f || vp_h <= 1.0f) {
    dst.active.store(false, std::memory_order_relaxed);
    return;
  }
  dst.u0.store((x0 - vp_x) / vp_w, std::memory_order_relaxed);
  dst.v0.store((y0 - vp_y) / vp_h, std::memory_order_relaxed);
  dst.u1.store((x1 - vp_x) / vp_w, std::memory_order_relaxed);
  dst.v1.store((y1 - vp_y) / vp_h, std::memory_order_relaxed);
  dst.active.store(true, std::memory_order_release);
}

static bool PointInMobileExcludeRect(const MobileUiExcludeRect& r, float u, float v) {
  if (!r.active.load(std::memory_order_acquire)) return false;
  return u >= r.u0.load(std::memory_order_relaxed) &&
         u <= r.u1.load(std::memory_order_relaxed) &&
         v >= r.v0.load(std::memory_order_relaxed) &&
         v <= r.v1.load(std::memory_order_relaxed);
}

struct SettingEntry {
  const char* key;
  std::atomic<int>* value;
  int default_val;
  int count;
};

static const SettingEntry kSettingEntries[kMenuItemCount] = {
  { "target_fps",    &g_target_fps_index,   kDefaultTargetFpsIdx,  kFpsCount },
  { "vsync",         &g_opt_vsync,          kDefaultVSync,         kVSyncCount },
  { "limiter",       &g_opt_limiter,        kLimiterMatchTargetHz, kLimiterCount },
  { "res",           &g_opt_res,            kRes720p,              kResCount },
  { "tex",           &g_opt_tex,            kDefaultTexFilter,     kTexCount },
  { "hud",           &g_opt_hud,            kHudVisible,           kHudCount },
  { "audio",         &g_opt_audio,          kAudioSafe,            kAudioCount },
  { "input_style",   &g_opt_input_style,    kDefaultInputStyle,    kInputStyleCount },
  { "ui_colliders",  &g_opt_ui_colliders,   kCollidersOff,         kCollidersCount },
  { "mouse_aim",     &g_opt_mouse_aim,      kDefaultMouseAim,      kAimModeCount },
  { "menu_mode",     &g_opt_menu_mode,      kMenuClickToTarget,    kMenuModeCount },
  { "sens",          &g_opt_sens,           kSensMedium,           kSensCount },
  { "mouse_swap",    &g_opt_mouse_swap,     kSwapAuto,             kSwapCount },
  { "touch_buttons", &g_opt_touch_controls, kTouchControlsShow,    kTouchControlsCount },
#if REX_PLATFORM_IOS
  { "low_power_scale", &g_opt_low_power_scale, 1,                  2 },
  { "renderer", &g_opt_renderer, peggle2::native_renderer::kRendererXenos, peggle2::native_renderer::kRendererCount },
#else
  { "edram_mode",    &g_opt_edram_mode,     kEdramAuto,            kEdramCount },
  { "graphics_api",  &g_opt_graphics_api,   kApiD3D12,             kApiCount },
  { "fsr_sharp",     &g_opt_fsr_sharp,      kDefaultFsrSharpIdx,   kFsrSharpCount },
  { "renderer",      &g_opt_renderer,       peggle2::native_renderer::kRendererNative, peggle2::native_renderer::kRendererCount },
#endif
  { "art_pack",        &g_opt_art_pack,        0,                    2 },
  { "magical_masters", &g_opt_magical_masters, 0,                    2 },
  { "power_mode",      &g_power_mode,         0,                    2 },
};

static std::filesystem::path GetExeDirectory();

static std::filesystem::path GetRecompLauncherDataDir() {
#if !REX_PLATFORM_IOS
#ifdef _WIN32
  if (const wchar_t* v = _wgetenv(L"RECOMPLAUNCHER_DATA"); v && v[0] != L'\0') {
    return std::filesystem::path(v);
  }
#else
  if (const char* v = std::getenv("RECOMPLAUNCHER_DATA"); v && v[0] != L'\0') {
    return std::filesystem::path(v);
  }
#endif
#endif
  return {};
}

static std::filesystem::path GetWritableAppDirectory() {
  if (auto rl_dir = GetRecompLauncherDataDir(); !rl_dir.empty()) {
    return rl_dir;
  }
  return GetExeDirectory();
}

static std::filesystem::path g_settings_ini_path;
static std::filesystem::path g_active_config_path;
static std::mutex g_settings_io_mutex;
static bool g_ini_had_target_fps = false;
static bool g_ini_had_edram_mode = false;
static bool g_ini_had_graphics_api = false;
static bool g_ini_had_tex = false;
static bool g_ini_had_fsr_sharp = false;
static bool g_ini_had_renderer = false;

static void SaveUserSettings() {
  std::lock_guard<std::mutex> lock(g_settings_io_mutex);
  if (g_settings_ini_path.empty()) return;
  std::error_code ec;
  if (!g_settings_ini_path.parent_path().empty()) {
    std::filesystem::create_directories(g_settings_ini_path.parent_path(), ec);
  }
  std::ofstream out(g_settings_ini_path, std::ios::trunc);
  if (!out.is_open()) return;
  out << "# Peggle 2 F1 Settings Menu (auto-saved)\n";
  for (const auto& e : kSettingEntries) {
    out << e.key << "=" << e.value->load(std::memory_order_relaxed) << "\n";
  }
}

static void LoadUserSettings(const std::filesystem::path& path) {
  bool reset_saved_30hz = false;
  {
    std::lock_guard<std::mutex> lock(g_settings_io_mutex);
    g_settings_ini_path = path;
    std::ifstream in(path);
    if (!in.is_open()) return;
    std::string line;
    auto trim_ascii = [](std::string_view sv) {
      while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) sv.remove_prefix(1);
      while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) sv.remove_suffix(1);
      return sv;
    };
    while (std::getline(in, line)) {
      std::string_view sv = trim_ascii(line);
      if (sv.empty() || sv.front() == '#' || sv.front() == ';' || sv.front() == '[') continue;
      auto eq = sv.find('=');
      if (eq == std::string_view::npos) continue;
      std::string key(trim_ascii(sv.substr(0, eq)));
      std::string val_str(trim_ascii(sv.substr(eq + 1)));
      if (key.empty() || val_str.empty()) continue;
      int val = 0;
      if (val_str == "true" || val_str == "True" || val_str == "TRUE") {
        val = 1;
      } else if (val_str == "false" || val_str == "False" || val_str == "FALSE") {
        val = 0;
      } else {
        try {
          val = std::stoi(val_str);
        } catch (...) {
          continue;
        }
      }
      if (key == "mouse") {
        g_opt_input_style.store(val == 0 ? kInputControllerOnly : kInputPcMouse,
                                std::memory_order_relaxed);
        continue;
      }
      for (const auto& e : kSettingEntries) {
        if (key == e.key && val >= 0 && val < e.count) {
          if (key == "target_fps") {
            g_ini_had_target_fps = true;
#if REX_PLATFORM_IOS
            val = TargetFpsIndexFromHz(kFpsPresets[val].hz);
#else
            if (val == kFps30) {
              val = kDefaultTargetFpsIdx;
              reset_saved_30hz = true;
            }
#endif
          }
#if !REX_PLATFORM_IOS
          if (key == "edram_mode") g_ini_had_edram_mode = true;
          else if (key == "graphics_api") g_ini_had_graphics_api = true;
          else if (key == "fsr_sharp") g_ini_had_fsr_sharp = true;
          else if (key == "renderer") g_ini_had_renderer = true;
#endif
          if (key == "tex") g_ini_had_tex = true;
          e.value->store(val, std::memory_order_relaxed);
          break;
        }
      }
    }
  }
  if (reset_saved_30hz) {
    SaveUserSettings();
  }
}

static void UpdateTomlKeyLine(const std::filesystem::path& config_path,
                              std::initializer_list<const char*> match_keys,
                              const std::string& new_line, bool insert_at_front) {
  if (config_path.empty()) return;
  std::vector<std::string> lines;
  {
    std::ifstream in(config_path);
    std::string line;
    bool replaced = false;
    while (std::getline(in, line)) {
      std::string trimmed = line;
      while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) {
        trimmed.erase(trimmed.begin());
      }
      bool matched = false;
      if (trimmed.find('=') != std::string::npos) {
        for (const char* k : match_keys) {
          const size_t klen = std::strlen(k);
          if (trimmed.rfind(k, 0) == 0 &&
              (trimmed.size() == klen || trimmed[klen] == ' ' || trimmed[klen] == '\t' ||
               trimmed[klen] == '=')) {
            matched = true;
            break;
          }
        }
      }
      if (matched) {
        if (!replaced) {
          lines.push_back(new_line);
          replaced = true;
        }
      } else {
        lines.push_back(line);
      }
    }
    if (!replaced) {
      if (insert_at_front) {
        lines.insert(lines.begin(), new_line);
      } else {
        lines.push_back(new_line);
      }
    }
  }
  std::error_code ec;
  if (!config_path.parent_path().empty()) {
    std::filesystem::create_directories(config_path.parent_path(), ec);
  }
  std::ofstream out(config_path, std::ios::trunc);
  for (const auto& l : lines) {
    out << l << "\n";
  }
}

#if !REX_PLATFORM_IOS
static const char* GetActiveGraphicsApiName() {
  if (auto* rt = rex::Runtime::instance()) {
    if (auto* gs = rt->graphics_system()) {
      const std::string gs_name = gs->name();
      if (gs_name == "Vulkan") return "Vulkan";
      if (gs_name == "D3D12") return "D3D12";
    }
  }
  const std::string cfg = REXCVAR_QUERY(std::string, gpu_backend);
  if (cfg == "vulkan") return "Vulkan";
  return "D3D12";
}

static void ApplyGraphicsApiSetting(int api, bool persist_toml) {
  const char* val = (api == kApiVulkan) ? "vulkan" : "d3d12";
  if (persist_toml) {
    std::filesystem::path cfg = g_active_config_path;
    if (!cfg.empty()) {
      std::lock_guard<std::mutex> lock(g_settings_io_mutex);
      UpdateTomlKeyLine(cfg, {"gpu_backend"},
                        std::string("gpu_backend = \"") + val + "\"", true);
    }
  } else {
    rex::cvar::SetFlagByName("gpu_backend", val);
  }
}

static void ApplyFsrSharpnessSetting(int sharp_idx, bool persist_toml) {
  const int clamped = std::clamp(sharp_idx, 0, kFsrSharpCount - 1);
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.2f", kFsrSharpPresets[clamped].reduction);
  rex::cvar::SetFlagByName("present_fsr_sharpness_reduction", buf);
  peggle2::native_renderer::SetTexUpscaleOption(
      g_opt_tex.load(std::memory_order_relaxed), kFsrSharpPresets[clamped].reduction);
  rex::ui::Presenter::RefreshGuestOutputPaintConfig();
  if (persist_toml) {
    std::filesystem::path cfg = g_active_config_path;
    if (!cfg.empty()) {
      std::lock_guard<std::mutex> lock(g_settings_io_mutex);
      UpdateTomlKeyLine(cfg, {"present_fsr_sharpness_reduction"},
                        std::string("present_fsr_sharpness_reduction = ") + buf, false);
    }
  }
}
#endif

static void ApplyRendererSetting(int mode, bool notify) {
  const int clamped = (mode == peggle2::native_renderer::kRendererXenos)
                          ? peggle2::native_renderer::kRendererXenos
                          : peggle2::native_renderer::kRendererNative;
  peggle2::native_renderer::SetRendererMode(clamped);
  if (clamped == peggle2::native_renderer::kRendererXenos) {
    rex::ui::Presenter::SetBypassXenosPm4(false);
    rex::ui::Presenter::SetScreenWatcherPaused(false);
  }
  if (notify) {
    peggle2::native_renderer::NotifyNativeRendererToggle();
  }
}

#if !REX_PLATFORM_IOS
static void ApplyEdramModeSetting(int mode, bool persist_toml) {
  const char* d3d12_val = "";
  const char* vk_val = "";
  if (mode == kEdramRtv) {
    d3d12_val = "rtv";
    vk_val = "fbo";
  } else if (mode == kEdramRov) {
    d3d12_val = "rov";
    vk_val = "fsi";
  }
  if (persist_toml) {
    std::filesystem::path cfg = g_active_config_path;
    if (!cfg.empty()) {
      std::lock_guard<std::mutex> lock(g_settings_io_mutex);
      UpdateTomlKeyLine(cfg, {"render_target_path_d3d12"},
                        std::string("render_target_path_d3d12 = \"") + d3d12_val + "\"", false);
      UpdateTomlKeyLine(cfg, {"render_target_path_vulkan"},
                        std::string("render_target_path_vulkan = \"") + vk_val + "\"", false);
    }
  }
  // Setting the active backend's cvar triggers ReinitializeBackendContext() via ReXApp callback.
  rex::cvar::SetFlagByName("render_target_path_d3d12", d3d12_val);
  rex::cvar::SetFlagByName("render_target_path_vulkan", vk_val);
}

static int FsrSharpnessIndexFromReduction(double val) {
  int best = kDefaultFsrSharpIdx;
  double best_diff = 1e9;
  for (int i = 0; i < kFsrSharpCount; ++i) {
    double d = std::abs(double(kFsrSharpPresets[i].reduction) - val);
    if (d < best_diff) {
      best_diff = d;
      best = i;
    }
  }
  return best;
}
#endif

static const char* GetTexFilterName(int idx) {
  static const char* const kNames[kTexCount] = {
    "Bilinear (720p)",
    "Bicubic (CAS)",
#if REX_PLATFORM_IOS
    "Point (Nearest)",
#else
    "FSR 1.0",
    "Point (Nearest)",
#endif
  };
  return kNames[(idx >= 0 && idx < kTexCount) ? idx : 0];
}

static void ApplyTexFilterSetting(int effective_tex_idx, bool persist_toml) {
  rex::cvar::SetFlagByName("texture_upscale_mode", std::to_string(effective_tex_idx));
  const char* effect_str = "bilinear";
  const char* cas_str = "0.0";
  if (effective_tex_idx == kTexAniso) {
    effect_str = "cas";
    cas_str = "0.85";
#if !REX_PLATFORM_IOS
  } else if (effective_tex_idx == kTexFsr) {
    effect_str = "fsr";
    cas_str = "0.0";
#endif
  } else if (effective_tex_idx == kTexOverride) {
    effect_str = "point";
    cas_str = "1.0";
  }
  rex::cvar::SetFlagByName("present_effect", effect_str);
  rex::cvar::SetFlagByName("present_cas_additional_sharpness", cas_str);
#if !REX_PLATFORM_IOS
  ApplyFsrSharpnessSetting(g_opt_fsr_sharp.load(std::memory_order_relaxed), false);
  if (g_native_preview_overlay) {
    g_native_preview_overlay->SetTexFilterPoint(effective_tex_idx == kTexOverride);
  }
  if (persist_toml) {
    std::filesystem::path cfg = g_active_config_path;
    if (!cfg.empty()) {
      std::lock_guard<std::mutex> lock(g_settings_io_mutex);
      UpdateTomlKeyLine(cfg, {"present_effect"},
                        std::string("present_effect = \"") + effect_str + "\"", false);
    }
  }
#else
  (void)persist_toml;
  peggle2::native_renderer::SetTexUpscaleOption(effective_tex_idx == kTexOverride ? 3 : 0, 0.f);
  rex::ui::Presenter::RefreshGuestOutputPaintConfig();
#endif
}

static void StepCheatItem(int index, int dir) {
  switch (index) {
    case 0: {
      bool cur = peggle2::cheats::g_cheat_infinite_balls.load(std::memory_order_relaxed);
      peggle2::cheats::g_cheat_infinite_balls.store(!cur, std::memory_order_relaxed);
      break;
    }
    case 1: {
      bool cur = peggle2::cheats::g_cheat_all_powerups.load(std::memory_order_relaxed);
      peggle2::cheats::g_cheat_all_powerups.store(!cur, std::memory_order_relaxed);
      break;
    }
    case 2: {
      int cur = peggle2::cheats::g_cheat_peg_color.load(std::memory_order_relaxed);
      int next = (cur + dir + peggle2::cheats::kPegColorCount) % peggle2::cheats::kPegColorCount;
      peggle2::cheats::g_cheat_peg_color.store(next, std::memory_order_relaxed);
      break;
    }
    case 3:
      if (dir > 0) peggle2::cheats::RequestBeatLevelInstantly();
      break;
    case 4:
      if (dir > 0) peggle2::cheats::ResetAllCheats();
      break;
    case 5:
      if (dir > 0) g_cheats_submenu_open.store(false, std::memory_order_relaxed);
      break;
    default:
      break;
  }
}

static void StepSettingItem(int index, int dir) {
  if (index == kMenuIdxInstallMm) {
    if (dir > 0) {
      LaunchMagicalMastersInstaller();
    }
    return;
  }
  if (index == kMenuIdxCheats) {
    if (dir > 0) {
      g_selected_cheat_item.store(0, std::memory_order_relaxed);
      g_cheats_submenu_open.store(true, std::memory_order_relaxed);
    }
    return;
  }
  if (index == 0) {
    int cur = g_target_fps_index.load(std::memory_order_relaxed);
    g_target_fps_index.store(StepFpsPresetIndex(cur, dir), std::memory_order_relaxed);
    SaveUserSettings();
    return;
  }
  if (index < 0 || index >= kMenuItemCount) return;
  const auto& e = kSettingEntries[index];
  int cur = e.value->load(std::memory_order_relaxed);
  int next = (cur + dir + e.count) % e.count;
  e.value->store(next, std::memory_order_relaxed);
  if (index == 4) {
#if !REX_PLATFORM_IOS
    ApplyTexFilterSetting(next, true);
#endif
#if !REX_PLATFORM_IOS
  } else if (index == 14) {
    ApplyEdramModeSetting(next, true);
  } else if (index == 15) {
    ApplyGraphicsApiSetting(next, true);
  } else if (index == 16) {
    ApplyFsrSharpnessSetting(next, true);
#endif
  } else if (index == kMenuIdxRenderer) {
    ApplyRendererSetting(next, true);
  } else if (index == kMenuIdxArtPack) {
    peggle2::hd::GetHdTexturePack().SetEnabled(next == 0);
  }
  SaveUserSettings();
}

static void StepActiveMenuSelection(int delta) {
  if (g_cheats_submenu_open.load(std::memory_order_relaxed)) {
    int cur = g_selected_cheat_item.load(std::memory_order_relaxed);
    g_selected_cheat_item.store(
        (cur + delta + kCheatMenuItemCount) % kCheatMenuItemCount,
        std::memory_order_relaxed);
  } else {
    int cur = g_selected_menu_item.load(std::memory_order_relaxed);
    g_selected_menu_item.store(
        (cur + delta + kMainMenuRowCount) % kMainMenuRowCount,
        std::memory_order_relaxed);
  }
}

static void StepActiveMenuItem(int dir) {
  if (g_cheats_submenu_open.load(std::memory_order_relaxed)) {
    StepCheatItem(g_selected_cheat_item.load(std::memory_order_relaxed), dir);
  } else {
    StepSettingItem(g_selected_menu_item.load(std::memory_order_relaxed), dir);
  }
}

static void HandleMenuBack() {
  if (g_cheats_submenu_open.load(std::memory_order_relaxed)) {
    g_cheats_submenu_open.store(false, std::memory_order_relaxed);
  } else {
    g_menu_open.store(false, std::memory_order_relaxed);
  }
}

static void ResetUserSettings() {
  for (const auto& e : kSettingEntries) {
    e.value->store(e.default_val, std::memory_order_relaxed);
  }
#if !REX_PLATFORM_IOS
  ApplyEdramModeSetting(kEdramAuto, true);
  ApplyGraphicsApiSetting(kApiD3D12, true);
  ApplyFsrSharpnessSetting(kDefaultFsrSharpIdx, true);
  ApplyTexFilterSetting(kDefaultTexFilter, true);
#endif
  ApplyRendererSetting(g_opt_renderer.load(), true);
  peggle2::hd::GetHdTexturePack().SetEnabled(true);
  SaveUserSettings();
}

// Telemetry Counters
static std::atomic<uint32_t> g_vdswap_calls{0};
static std::atomic<uint64_t> g_hook_total_calls{0};
static std::atomic<uint32_t> g_f2c8_updates{0};
static std::atomic<uint32_t> g_rate_hook_hz{0};
static std::atomic<uint32_t> g_rate_vdswap_hz{0};
static std::atomic<uint32_t> g_rate_gpuswap_hz{0};
static std::atomic<uint32_t> g_rate_gpu_draws_hz{0};
static std::atomic<uint32_t> g_rate_gpu_resolves_hz{0};
static std::atomic<uint64_t> g_gpu_early_returns{0};
static std::atomic<uint64_t> g_gpu_fence_timeouts{0};
static std::atomic<int> g_gpu_device_lost{0};
static std::atomic<uint32_t> g_rate_vblank_hz{0};
static std::atomic<uint32_t> g_rate_present_hz{0};
static std::atomic<uint32_t> g_guest_gpu_timeout_count{0};
static std::atomic<bool> g_input_debug_game_active{false};
static std::atomic<bool> g_input_debug_ctrl_active{false};
static std::atomic<bool> g_input_debug_cursor_valid{false};
static std::atomic<float> g_input_debug_cursor_nx{0.0f};
static std::atomic<float> g_input_debug_cursor_ny{0.0f};
static std::atomic<bool> g_input_debug_primary_down{false};
static std::atomic<uint16_t> g_input_debug_buttons{0};
static std::atomic<bool> g_manual_diag_requested{false};
static std::atomic<int64_t> g_manual_dump_flash_until_ms{0};
static std::atomic<uint32_t> g_main_xthread_tid{0};
static std::atomic<const char*> g_main_xthread_stage{"guest"};
static std::atomic<bool> g_guest_hang_detected{false};
static std::atomic<bool> g_hang_is_gpu_stall{false};
static std::mutex g_hang_hud_mutex;
static char g_hang_hud_state[160]{};

struct ScopedMainThreadStage {
  const char* prev;
  explicit ScopedMainThreadStage(const char* stage)
      : prev(g_main_xthread_stage.exchange(stage, std::memory_order_release)) {
#ifdef _WIN32
    if (g_main_xthread_tid.load(std::memory_order_relaxed) == 0) {
      g_main_xthread_tid.store(static_cast<uint32_t>(GetCurrentThreadId()),
                               std::memory_order_relaxed);
    }
#endif
  }
  ~ScopedMainThreadStage() { g_main_xthread_stage.store(prev, std::memory_order_release); }
};

#ifndef PEGGLE2_BUILD_SHA
#define PEGGLE2_BUILD_SHA "unknown"
#endif

static const char* GetAppBuildSha() {
  constexpr const char* kSha = PEGGLE2_BUILD_SHA;
  return (kSha[0] != '\0') ? kSha : "unknown";
}

constexpr int64_t kGuestHookIntervalNs = 16'666'667LL;

static int64_t QpcTicksToNs(int64_t ticks, int64_t freq) {
  if (freq <= 0) return 0;
  const int64_t whole_sec = ticks / freq;
  const int64_t rem_ticks = ticks % freq;
  return whole_sec * 1'000'000'000LL + (rem_ticks * 1'000'000'000LL) / freq;
}

#if defined(__APPLE__) && !defined(_WIN32)
static const mach_timebase_info_data_t& GetAppleTimebase() {
  static mach_timebase_info_data_t s_tb = []() {
    mach_timebase_info_data_t tb{};
    mach_timebase_info(&tb);
    if (tb.denom == 0) tb.numer = tb.denom = 1;
    return tb;
  }();
  return s_tb;
}
#endif

static int64_t MonotonicGuestClockNs() {
#ifdef _WIN32
  static LARGE_INTEGER s_qpc_freq = []() {
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    return f;
  }();
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return QpcTicksToNs(now.QuadPart, s_qpc_freq.QuadPart);
#elif defined(__APPLE__)
  const auto& tb = GetAppleTimebase();
  const uint64_t t = mach_absolute_time();
  const uint64_t whole = t / tb.denom;
  const uint64_t rem = t % tb.denom;
  return static_cast<int64_t>(whole * tb.numer + (rem * tb.numer) / tb.denom);
#else
  struct timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1'000'000'000LL + static_cast<int64_t>(ts.tv_nsec);
#endif
}

static int64_t AdvanceGuestHookDeadlineNs(int64_t prev_deadline_ns, int64_t wake_ns) {
  // Prevent post-stall catch-up bursts while allowing <=250 us phase recovery for steady 60.0 Hz.
  const int64_t next_dl = prev_deadline_ns + kGuestHookIntervalNs;
  const int64_t min_next = wake_ns + kGuestHookIntervalNs - 1'500'000LL;
  return (next_dl < min_next) ? (wake_ns + kGuestHookIntervalNs) : next_dl;
}

// Advances a 60.0 Hz fixed-step accumulator after Step 1 consumes one 16.6667 ms tick.
// Returns true only when accumulated wall time warrants executing Step 2 as a catch-up tick.
static bool StepFixedSimAccumulator(int64_t dt_ns, int64_t& acc_ns) {
  const int64_t clamped_dt_ns = std::clamp(dt_ns, int64_t{0}, int64_t{50'000'000LL});
  acc_ns += clamped_dt_ns - kGuestHookIntervalNs;
  if (acc_ns < -kGuestHookIntervalNs) {
    acc_ns = -kGuestHookIntervalNs;
  }
  // 1 ms jitter margin lets a ~32.5 ms 30 Hz swap catch up while ignoring normal ~17 ms swap jitter.
  constexpr int64_t kCatchUpThresholdNs = kGuestHookIntervalNs - 1'000'000LL;
  if (acc_ns >= kCatchUpThresholdNs) {
    acc_ns -= kGuestHookIntervalNs;
    return true;
  }
  return false;
}

static bool PaceGuestSimSecondStep() {
  static bool s_initialized = false;
  static int64_t s_prev_ns = 0;
  static int64_t s_acc_ns = 0;
  static uint64_t s_last_bg_pause_count = 0;

  const uint64_t bg_cnt = rex::GetAppBackgroundPauseCount();
  const int64_t now_ns = MonotonicGuestClockNs();
  if (!s_initialized || bg_cnt != s_last_bg_pause_count || (now_ns - s_prev_ns) > 250'000'000LL) {
    s_last_bg_pause_count = bg_cnt;
    s_prev_ns = now_ns;
    s_acc_ns = 0;
    s_initialized = true;
    return false;
  }
  const int64_t dt_ns = now_ns - s_prev_ns;
  s_prev_ns = now_ns;
  return StepFixedSimAccumulator(dt_ns, s_acc_ns);
}

static int64_t ClampGuestHookSleepNs(int64_t rem_ns) {
  return std::clamp(rem_ns, int64_t{0}, int64_t{33'000'000LL});
}

static std::atomic<unsigned> g_pacer_wakes{0};

static float PaceGuestHook60Hz() {
  ScopedMainThreadStage stage_guard("PaceGuestHook60Hz");
  static std::mutex s_hook_pacer_mutex;
  static bool s_initialized = false;
  static int64_t s_next_deadline_ns = 0;
  static uint64_t s_last_bg_pause_count = 0;

  if (rex::IsAppBackgroundPaused()) {
    rex::WaitWhileAppBackgroundPaused();
    std::lock_guard<std::mutex> lock(s_hook_pacer_mutex);
    s_initialized = false;
  }

  int64_t deadline_ns = 0;
  {
    std::lock_guard<std::mutex> lock(s_hook_pacer_mutex);
    const uint64_t bg_cnt = rex::GetAppBackgroundPauseCount();
    const int64_t now_ns = MonotonicGuestClockNs();
    if (!s_initialized || bg_cnt != s_last_bg_pause_count ||
        s_next_deadline_ns > now_ns + 100'000'000LL) {
      s_last_bg_pause_count = bg_cnt;
      s_next_deadline_ns = now_ns + kGuestHookIntervalNs;
      s_initialized = true;
      return 0.0f;
    }
    deadline_ns = s_next_deadline_ns;
    if (now_ns >= deadline_ns) {
      s_next_deadline_ns = AdvanceGuestHookDeadlineNs(deadline_ns, now_ns);
      return 0.0f;
    }
  }

  const int64_t sleep_start_ns = MonotonicGuestClockNs();
#ifdef _WIN32
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
  struct HiResTimerHandle {
    HANDLE h = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    ~HiResTimerHandle() {
      if (h) CloseHandle(h);
    }
  };
  thread_local HiResTimerHandle tls_timer;
  if (tls_timer.h) {
    while (true) {
      const int64_t cur_ns = MonotonicGuestClockNs();
      if (cur_ns - sleep_start_ns > 40'000'000LL) break;
      const int64_t rem_ns = ClampGuestHookSleepNs(deadline_ns - cur_ns);
      if (rem_ns <= 0) break;
      const int64_t margin = g_power_mode.load(std::memory_order_relaxed) ? 0 : 200'000;
      if (rem_ns > margin + 100'000) {
        const int64_t wait_100ns = (rem_ns - margin) / 100LL;
        LARGE_INTEGER due{};
        due.QuadPart = -wait_100ns;
        if (SetWaitableTimer(tls_timer.h, &due, 0, nullptr, nullptr, FALSE)) {
          WaitForSingleObject(tls_timer.h, 35);
          g_pacer_wakes.fetch_add(1, std::memory_order_relaxed);
        } else {
          Sleep(1);
        }
      } else {
#if defined(__x86_64__) || defined(_M_X64)
        _mm_pause();
#else
        YieldProcessor();
#endif
      }
    }
  } else {
    static std::once_flag s_win_period_once;
    std::call_once(s_win_period_once, []() { timeBeginPeriod(1); });
    while (true) {
      const int64_t cur_ns = MonotonicGuestClockNs();
      const int64_t rem_ns = deadline_ns - cur_ns;
      if (rem_ns <= 0) break;
      std::this_thread::sleep_for(std::chrono::nanoseconds(rem_ns));
      g_pacer_wakes.fetch_add(1, std::memory_order_relaxed);
    }
  }
#elif defined(__APPLE__)
  const auto& tb = GetAppleTimebase();
  const int64_t rem_ns = deadline_ns - sleep_start_ns;
  if (rem_ns > 0) {
    const uint64_t rem_ticks =
        (static_cast<uint64_t>(rem_ns) / tb.numer) * tb.denom +
        ((static_cast<uint64_t>(rem_ns) % tb.numer) * tb.denom) / tb.numer;
    mach_wait_until(mach_absolute_time() + rem_ticks);
  }
#else
  struct timespec ts{};
  ts.tv_sec = static_cast<time_t>(deadline_ns / 1'000'000'000LL);
  ts.tv_nsec = static_cast<long>(deadline_ns % 1'000'000'000LL);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr) == EINTR) {}
#endif

  const int64_t wake_ns = MonotonicGuestClockNs();
  {
    std::lock_guard<std::mutex> lock(s_hook_pacer_mutex);
    if (rex::IsAppBackgroundPaused()) {
      s_initialized = false;
    } else {
      s_next_deadline_ns = AdvanceGuestHookDeadlineNs(deadline_ns, wake_ns);
    }
  }
  return static_cast<float>(std::max<int64_t>(0, wake_ns - sleep_start_ns)) / 1'000'000.0f;
}
static std::atomic<float> g_telemetry_rendered_fps{60.0f};
static std::atomic<float> g_telemetry_host_fps{60.0f};
static std::atomic<float> g_telemetry_sim_fps{60.0f};
static std::atomic<float> g_telemetry_host_p99_ms{16.67f};
static std::atomic<float> g_telemetry_host_max_ms{16.67f};
static std::atomic<float> g_guest_median_ms{0};
static std::atomic<float> g_telemetry_guest_p99_ms{16.67f};
static std::atomic<float> g_telemetry_guest_max_ms{16.67f};
static std::atomic<int16_t> g_telemetry_stick_lx{0};
static std::atomic<uint16_t> g_telemetry_buttons{0};
std::atomic<float> g_vdswap_elapsed_ms{16.667f};

struct FrameTimeSummary {
  size_t count = 0;
  float p50 = 0.0f;
  float p95 = 0.0f;
  float p99 = 0.0f;
  float max = 0.0f;
  uint32_t over20 = 0;
  uint32_t over33 = 0;
};

class FrameTimeWindow {
 public:
  void Push(float ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    samples_.push_back(ms);
  }

  FrameTimeSummary Consume() {
    std::vector<float> local;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      local.swap(samples_);
    }
    FrameTimeSummary s{};
    s.count = local.size();
    if (local.empty()) return s;
    for (float v : local) {
      if (v > 20.0f) ++s.over20;
      if (v > 33.34f) ++s.over33;
    }
    std::sort(local.begin(), local.end());
    auto pct = [&](double p) -> float {
      size_t idx = static_cast<size_t>(p * static_cast<double>(local.size() - 1));
      return local[idx];
    };
    s.p50 = pct(0.50);
    s.p95 = pct(0.95);
    s.p99 = pct(0.99);
    s.max = local.back();
    return s;
  }

 private:
  std::mutex mutex_;
  std::vector<float> samples_;
};

static FrameTimeWindow g_guest_ft_window;
static FrameTimeWindow g_host_ft_window;
static std::atomic<bool> g_mouse_direct_active{false};
static std::atomic<float> g_mouse_target_angle{0.0f};
static std::atomic<float> g_real_guest_turret_angle{0.0f};
static std::atomic<int64_t> g_last_aim_update_ms{0};
static std::atomic<uint64_t> g_current_frame{0};
static std::atomic<uint64_t> g_guest_gameplay_frame_tick{0};
static std::atomic<uint32_t> g_last_board_obj{0};
static std::atomic<bool> g_touch_dragging{false};
static std::atomic<float> g_hud_cursor_nx{0.5f};
static std::atomic<float> g_hud_cursor_ny{0.5f};
static std::atomic<bool> g_hud_cursor_valid{false};
static std::atomic<int> g_hud_flash_zone{-1}; // 0=power, 1=pause, 2=playfield
static std::atomic<int> g_hud_flash_ticks{0};
static std::atomic<const char*> g_telemetry_hover_id{"none"};

// ---------------------------------------------------------------------------
// Engine-Monitored 2D Collider & Gameplay Zone Helpers
// ---------------------------------------------------------------------------
struct ViewportRect {
  float x = 0.0f;
  float y = 0.0f;
  float w = 1280.0f;
  float h = 720.0f;
};

static inline ViewportRect Compute16x9Viewport(float client_w, float client_h) {
  constexpr float kTargetAspect = 16.0f / 9.0f;
  ViewportRect vp{0.0f, 0.0f, client_w, client_h};
  if (client_w <= 1.0f || client_h <= 1.0f) return vp;
  float client_aspect = client_w / client_h;
  if (client_aspect > kTargetAspect) {
    vp.w = client_h * kTargetAspect;
    vp.x = 0.5f * (client_w - vp.w);
  } else if (client_aspect < kTargetAspect) {
    vp.h = client_w / kTargetAspect;
    vp.y = 0.5f * (client_h - vp.h);
  }
  return vp;
}

// True 1280x720 Balljector pivot (741, 45) + parabolic gravity arc compensation adopted from peggle2-mac.
static float ComputeBallisticAimAngle(float norm_x, float norm_y) {
  constexpr float kGuestW = 1280.0f;
  constexpr float kGuestH = 720.0f;
  constexpr float kGunPivotX = 741.0f;
  constexpr float kGunPivotY = 45.0f;
  constexpr float kAimMuzzle = 80.0f;
  constexpr float kAimCurvature = 0.0011f;

  const float dx0 = norm_x * kGuestW - kGunPivotX;
  const float dy0 = (std::max)(15.0f, norm_y * kGuestH - kGunPivotY);
  const float d0 = std::hypot(dx0, dy0);
  if (d0 < 1.0f) return 0.0f;

  float ux = dx0 / d0;
  float uy = dy0 / d0;
  for (int iter = 0; iter < 3; ++iter) {
    const float dx = (d0 > kAimMuzzle + 10.0f) ? (dx0 - ux * kAimMuzzle) : dx0;
    const float dy = (d0 > kAimMuzzle + 10.0f) ? (dy0 - uy * kAimMuzzle) : dy0;
    const float X = std::fabs(dx);
    const float Y = dy;
    const float a = kAimCurvature * X * X * 0.5f;
    const float disc = X * X - 4.0f * a * (a - Y);
    if (X > 1.0f && a > 1e-6f && disc >= 0.0f) {
      const float sx = std::copysign(1.0f, dx);
      const float sy = (-X + std::sqrt(disc)) / (2.0f * a);
      const float len = std::hypot(sx, sy);
      if (len > 1e-6f) {
        ux = sx / len;
        uy = sy / len;
        continue;
      }
    }
    const float nl = std::hypot(dx, dy);
    if (nl > 1e-6f) {
      ux = dx / nl;
      uy = dy / nl;
    }
  }
  return std::clamp(std::atan2(ux, uy), -1.48f, 1.48f);
}

// Xbox 360 left-stick inner deadzone is 7849; map angular error past deadzone with LT fine-aim.
static void ComputeDeadzoneCompensatedStick(float error_rad, int16_t& out_lx, uint8_t& out_lt) {
  const float abs_err = std::fabs(error_rad);
  if (abs_err <= 0.0035f) {
    out_lx = 0;
    out_lt = 0;
    return;
  }
  const float sign = (error_rad > 0.0f) ? 1.0f : -1.0f;
  if (abs_err <= 0.075f) {
    out_lt = 255;
    const float mag = 8300.0f + (abs_err / 0.075f) * 24400.0f;
    out_lx = static_cast<int16_t>(std::clamp(sign * mag, -32767.0f, 32767.0f));
  } else {
    out_lt = 0;
    const float mag = (std::min)(32767.0f, 14000.0f + (abs_err / 0.35f) * 18767.0f);
    out_lx = static_cast<int16_t>(std::clamp(sign * mag, -32767.0f, 32767.0f));
  }
}

struct GameplayZone {
  const char* id;
  const char* label;
  float x0, y0, x1, y1;
  uint16_t button_mask;
  bool is_aim_zone;
};

static constexpr GameplayZone kGameplayZones[3] = {
  {"hud_power", "Master Power [X]", 0.010f, 0.350f, 0.200f, 0.920f, 0x4000, false},
  {"hud_pause", "Pause [START]",    0.900f, 0.010f, 0.990f, 0.220f, 0x0010, false},
  {"board_aim", "Aim / Fire [A]",   0.205f, 0.010f, 0.985f, 0.985f, 0x1000, true},
};

static int HitTestGameplayZones(float nx, float ny) {
  if (nx < 0.0f || nx > 1.0f || ny < 0.0f || ny > 1.0f) return -1;
  for (int i = 0; i < 3; ++i) {
    if (nx >= kGameplayZones[i].x0 && nx <= kGameplayZones[i].x1 &&
        ny >= kGameplayZones[i].y0 && ny <= kGameplayZones[i].y1) {
      return i;
    }
  }
  return -1;
}

static void ForceTerminateProcess(int code) {
#ifdef _WIN32
  TerminateProcess(GetCurrentProcess(), static_cast<UINT>(code));
#else
  std::_Exit(code);
#endif
}

static bool IsEnvFlagEnabled(const char* name) {
#ifdef _WIN32
  char buf[32]{};
  DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
  return n > 0 && n < sizeof(buf) && buf[0] != '0';
#else
  const char* v = std::getenv(name);
  return v && v[0] && v[0] != '0';
#endif
}

static void AppendTcFileLog(const char* path, const char* msg) {
  std::ofstream f(path, std::ios::app);
  if (f.is_open()) {
    f << msg;
    f.flush();
  }
}

static void ArmStartupEnvWatchdogOnce() {
  static std::atomic<bool> s_armed{false};
  const bool tc = IsEnvFlagEnabled("PEGGLE_TEST_COLLIDERS");
  const bool ar = IsEnvFlagEnabled("PEGGLE_AUTO_REPLAY");
  if (!tc && !ar) return;
  if (s_armed.exchange(true, std::memory_order_relaxed)) return;
  if (tc) {
    AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log",
                    "[TC] Startup init: PEGGLE_TEST_COLLIDERS=1 -> OS watchdog armed (18000ms)\n");
  }
  const uint32_t sleep_ms = tc ? 18000u : 55000u;
  std::thread([sleep_ms]() {
    {
      std::ofstream wf("C:/Peggle2Recomp/tc_watchdog.log", std::ios::trunc);
      if (wf.is_open()) {
        wf << "Watchdog started\n";
        wf.flush();
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
    AppendTcFileLog("C:/Peggle2Recomp/tc_watchdog.log", "Watchdog timeout -> TerminateProcess\n");
    if (IsEnvFlagEnabled("PEGGLE_TEST_COLLIDERS")) {
      AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Watchdog 18000ms timeout -> TerminateProcess(0)\n");
    }
    rex_monitor::FlushReplayHitboxAudit();
    rex_monitor::FlushLog();
    fflush(stdout);
    ForceTerminateProcess(0);
  }).detach();
}

static const int g_env_watchdog_bootstrap = []() {
  ArmStartupEnvWatchdogOnce();
  return 1;
}();

#define TC_ASSERT(cond)                                                            \
  do {                                                                             \
    if (!(cond)) {                                                                 \
      char tc_buf_[320];                                                           \
      std::snprintf(tc_buf_, sizeof(tc_buf_), "[TC] FAIL line %d: %s\n", __LINE__, \
                    #cond);                                                        \
      AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", tc_buf_);                   \
      fprintf(stderr, "%s", tc_buf_);                                              \
      fflush(stderr);                                                              \
      ForceTerminateProcess(1);                                                    \
    }                                                                              \
  } while (0)

static void RunColliderSelfCheck() {
  const bool tc_log = IsEnvFlagEnabled("PEGGLE_TEST_COLLIDERS");
  if (tc_log) {
    AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] RunColliderSelfCheck: begin\n");
  }
  ViewportRect vp169 = Compute16x9Viewport(1920.0f, 1080.0f);
  TC_ASSERT(std::abs(vp169.x - 0.0f) < 0.01f && std::abs(vp169.w - 1920.0f) < 0.01f);
  ViewportRect vp_ultra = Compute16x9Viewport(2560.0f, 1080.0f);
  TC_ASSERT(std::abs(vp_ultra.w - 1920.0f) < 0.01f && std::abs(vp_ultra.x - 320.0f) < 0.01f);

  // Synthetic GPU 2D quad snapshot: 2 stacked rows of menu buttons, highlight starts top-left.
  rex_monitor::ClearTestState();
  RexGpuUiMonitorSnapshotMirror snap{};
  snap.frame_index = 100;
  snap.quad_count = 3;
  snap.quads[0] = {0.20f, 0.20f, 0.40f, 0.32f, 1, 1, 1, 1, 2, 0x01, 0, 80.0f}; // Top-left
  snap.quads[1] = {0.60f, 0.20f, 0.80f, 0.32f, 1, 1, 1, 2, 2, 0x00, 0, 0.0f};  // Top-right
  snap.quads[2] = {0.20f, 0.58f, 0.40f, 0.70f, 1, 1, 1, 3, 2, 0x00, 0, 0.0f};  // Bottom-left
  snap.has_highlight = 1;
  snap.highlight_rect = snap.quads[0];
  rex_monitor::InjectSyntheticSnapshotForTest(snap);

  // Clicking empty dead space with desktop mouse must emit 0; a quick mobile touch tap on
  // unmapped cutscenes / dialogue bubbles (tgt_idx < 0, is_touch_tap=true) must emit A (0x1000).
  auto dead = rex_monitor::StepMenuFocusServo(0.05f, 0.05f, true, true, false, 1000);
  TC_ASSERT(!dead.has_target && dead.buttons_or_mask == 0);
  auto dialogue_tap = rex_monitor::StepMenuFocusServo(0.05f, 0.05f, false, true, true, 1050);
  TC_ASSERT(!dialogue_tap.has_target && dialogue_tap.buttons_or_mask == 0x1000);

  // Hovering top-right while highlight is top-left must emit DPAD_RIGHT (0x0008).
  auto right_step = rex_monitor::StepMenuFocusServo(0.70f, 0.26f, true, false, false, 1200);
  TC_ASSERT(right_step.has_target && !right_step.aligned && right_step.buttons_or_mask == 0x0008);

  // Hovering bottom-left while highlight is top-left must emit DPAD_DOWN (0x0002).
  auto down_step = rex_monitor::StepMenuFocusServo(0.30f, 0.64f, true, false, false, 1400);
  TC_ASSERT(down_step.has_target && !down_step.aligned && down_step.buttons_or_mask == 0x0002);

  // Clicking top-left when highlight is aligned on top-left must emit A (0x1000).
  auto aligned_click = rex_monitor::StepMenuFocusServo(0.30f, 0.26f, true, true, false, 1600);
  TC_ASSERT(aligned_click.has_target && aligned_click.aligned && aligned_click.buttons_or_mask == 0x1000);

  // Gameplay fixed zones: HUD Power [X], Pause [START], Playfield Aim [A].
  TC_ASSERT(HitTestGameplayZones(0.10f, 0.60f) == 0);
  TC_ASSERT(HitTestGameplayZones(0.95f, 0.08f) == 1);
  TC_ASSERT(HitTestGameplayZones(0.50f, 0.50f) == 2);
  TC_ASSERT(HitTestGameplayZones(0.10f, 0.10f) == -1);
  if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 0 (synthetic quads + zones) passed\n");

  rex_monitor::ClearTestState();

  // Synthetic 320x180 Main Menu pixel test: UI Blue buttons + Yellow/Gold highlighted MULTIPLAYER.
  {
    constexpr uint32_t W = 320, H = 180;
    std::vector<uint8_t> frame(size_t(W) * H * 4, 0);
    auto fill_rect = [&](float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b) {
      const uint32_t px0 = uint32_t(x0 * W), py0 = uint32_t(y0 * H);
      const uint32_t px1 = uint32_t(x1 * W), py1 = uint32_t(y1 * H);
      const uint8_t luma = uint8_t((77u * r + 150u * g + 29u * b) >> 8);
      for (uint32_t y = py0; y < py1 && y < H; ++y) {
        for (uint32_t x = px0; x < px1 && x < W; ++x) {
          size_t off = (size_t(y) * W + x) * 4;
          frame[off + 0] = r;
          frame[off + 1] = g;
          frame[off + 2] = b;
          frame[off + 3] = luma;
        }
      }
    };
    fill_rect(0.24f, 0.18f, 0.34f, 0.32f, 180, 215, 245); // Glacier mountain (Landmark A)
    fill_rect(0.50f, 0.74f, 0.65f, 0.82f, 50, 155, 55);   // Green grass patch
    fill_rect(0.02f, 0.89f, 0.15f, 0.97f, 200, 40, 40);   // Red BACK
    fill_rect(0.16f, 0.91f, 0.83f, 0.99f, 20, 95, 110);   // Dark teal bar
    fill_rect(0.84f, 0.89f, 0.98f, 0.97f, 40, 195, 70);   // Green SELECT
    fill_rect(0.405f, 0.210f, 0.730f, 0.340f, 40, 140, 220);  // UI Blue SINGLE PLAYER
    fill_rect(0.440f, 0.365f, 0.760f, 0.485f, 240, 195, 30);  // Yellow/Gold MULTIPLAYER
    fill_rect(0.270f, 0.560f, 0.375f, 0.715f, 40, 140, 220);  // MENU BTN 0
    fill_rect(0.395f, 0.560f, 0.495f, 0.715f, 40, 140, 220);  // MENU BTN 1
    fill_rect(0.525f, 0.560f, 0.630f, 0.715f, 40, 140, 220);  // MENU BTN 2
    fill_rect(0.655f, 0.560f, 0.760f, 0.715f, 40, 140, 220);  // MENU BTN 3
    fill_rect(0.785f, 0.560f, 0.890f, 0.715f, 40, 140, 220);  // MENU BTN 4 (Exit)
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 1);
    rex_monitor::SetScreenForTest(SCREEN_MAIN_MENU);

    auto up_step = rex_monitor::StepMenuFocusServo(0.55f, 0.27f, true, false, false, 2000);
    TC_ASSERT(up_step.has_target && up_step.has_highlight && !up_step.aligned &&
              up_step.buttons_or_mask == 0x0001);  // DPAD_UP to SINGLE PLAYER

    RexScreenWatcherStatus st{};
    std::vector<RexCandidateButton> cands;
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU && cands.size() == 9 && st.has_cursor_rgb &&
              st.cursor_r == 40 && st.cursor_g == 140 && st.cursor_b == 220);

    // Clicking empty background (Target == None) must emit 0 and never fire A.
    auto miss_mp = rex_monitor::StepMenuFocusServo(0.60f, 0.50f, true, true, false, 2050);
    TC_ASSERT(!miss_mp.has_target && miss_mp.buttons_or_mask == 0);
    rex_monitor::StepMenuFocusServo(0.60f, 0.50f, true, false, false, 2450);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU);

    // Confirm hovering MENU BTN 4 (Exit door) stays on MAIN_MENU
    auto exit_step = rex_monitor::StepMenuFocusServo(0.83f, 0.64f, true, false, false, 2500);
    TC_ASSERT(exit_step.has_target && std::strcmp(exit_step.target_name, "MENU BTN 4") == 0);

    // Strict Row-2 Horizontal Rule + Store (MENU BTN 2) lower-half gold sample under teal banner
    fill_rect(0.440f, 0.365f, 0.760f, 0.485f, 40, 140, 220);  // MULTIPLAYER back to blue
    fill_rect(0.525f, 0.560f, 0.630f, 0.630f, 25, 110, 125);  // Teal banner
    fill_rect(0.525f, 0.635f, 0.630f, 0.715f, 240, 195, 30);  // Gold lower border on MENU BTN 2
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 2);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU && st.hl_row == 2 && st.hl_col == 2);
    auto row2_right1 = rex_monitor::StepMenuFocusServo(0.83f, 0.64f, true, false, false, 2600);
    TC_ASSERT(row2_right1.has_target && row2_right1.buttons_or_mask == 0x0008);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 3);
    auto row2_right2 = rex_monitor::StepMenuFocusServo(0.83f, 0.64f, true, false, false, 2800);
    TC_ASSERT(row2_right2.buttons_or_mask == 0x0008);  // Never falls back to DPAD_UP / DPAD_DOWN
    rex_monitor::ClearTestState();
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 0b (main menu pixels) passed\n");
  }

  // Click-locked state machine + Fix 1..5 regression tests.
  {
    constexpr uint32_t W = 320, H = 180;
    std::vector<uint8_t> frame(size_t(W) * H * 4, 0);
    auto clear_frame = [&](uint8_t r, uint8_t g, uint8_t b) {
      const uint8_t luma = uint8_t((77u * r + 150u * g + 29u * b) >> 8);
      for (size_t i = 0; i < size_t(W) * H; ++i) {
        frame[i * 4 + 0] = r;
        frame[i * 4 + 1] = g;
        frame[i * 4 + 2] = b;
        frame[i * 4 + 3] = luma;
      }
    };
    auto fill_rect = [&](float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b) {
      const uint32_t px0 = uint32_t(x0 * W), py0 = uint32_t(y0 * H);
      const uint32_t px1 = uint32_t(x1 * W), py1 = uint32_t(y1 * H);
      const uint8_t luma = uint8_t((77u * r + 150u * g + 29u * b) >> 8);
      for (uint32_t y = py0; y < py1 && y < H; ++y) {
        for (uint32_t x = px0; x < px1 && x < W; ++x) {
          size_t off = (size_t(y) * W + x) * 4;
          frame[off + 0] = r;
          frame[off + 1] = g;
          frame[off + 2] = b;
          frame[off + 3] = luma;
        }
      }
    };
    auto add_bottom_bar = [&]() {
      fill_rect(0.02f, 0.90f, 0.17f, 0.98f, 200, 40, 40);
      fill_rect(0.18f, 0.91f, 0.82f, 0.99f, 20, 95, 110);
      fill_rect(0.83f, 0.90f, 0.98f, 0.98f, 40, 195, 70);
    };
    auto draw_main_menu = [&](int hl_item) {
      clear_frame(95, 165, 225);
      add_bottom_bar();
      fill_rect(0.24f, 0.18f, 0.34f, 0.32f, 180, 215, 245);
      fill_rect(0.405f, 0.210f, 0.730f, 0.340f, hl_item == 0 ? 240 : 40, hl_item == 0 ? 195 : 140, hl_item == 0 ? 30 : 220);
      fill_rect(0.440f, 0.365f, 0.760f, 0.485f, hl_item == 1 ? 240 : 40, hl_item == 1 ? 195 : 140, hl_item == 1 ? 30 : 220);
      fill_rect(0.270f, 0.560f, 0.375f, 0.715f, 40, 140, 220);
      fill_rect(0.395f, 0.560f, 0.495f, 0.715f, 40, 140, 220);
      fill_rect(0.525f, 0.560f, 0.630f, 0.630f, 25, 110, 125);
      fill_rect(0.525f, 0.635f, 0.630f, 0.715f, hl_item == 2 ? 240 : 40, hl_item == 2 ? 195 : 140, hl_item == 2 ? 30 : 220);
      fill_rect(0.655f, 0.560f, 0.760f, 0.715f, hl_item == 3 ? 240 : 40, hl_item == 3 ? 195 : 140, hl_item == 3 ? 30 : 220);
      fill_rect(0.785f, 0.560f, 0.890f, 0.715f, 40, 140, 220);
    };
    auto draw_help_options = [&](int hl_row) {
      clear_frame(45, 70, 95);
      add_bottom_bar();
      fill_rect(0.32f, 0.15f, 0.59f, 0.89f, 35, 120, 200);
      for (int r = 0; r < 4; ++r) {
        const float y0 = 0.31f + float(r) * 0.11f;
        const bool g = (r == hl_row);
        fill_rect(0.35f, y0, 0.57f, y0 + 0.08f, g ? 240 : 40, g ? 195 : 140, g ? 30 : 220);
      }
    };
    auto draw_mp_menu = [&](int hl_row) {
      clear_frame(95, 165, 225);
      add_bottom_bar();
      static constexpr float kMpY[4] = {0.19f, 0.36f, 0.53f, 0.70f};
      for (int r = 0; r < 4; ++r) {
        const bool g = (r == hl_row);
        fill_rect(r == 0 ? 0.42f : 0.44f, kMpY[r], r == 0 ? 0.73f : 0.71f, kMpY[r] + 0.13f,
                  g ? 240 : 40, g ? 195 : 140, g ? 30 : 220);
      }
    };

    RexScreenWatcherStatus st{};
    std::vector<RexCandidateButton> cands;

    // 1. Starts on SCREEN_TITLE with Count=0 during EA white splash & black autosave; empty clicks do nothing.
    rex_monitor::ClearTestState();
    clear_frame(245, 245, 245);  // White EA splash
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 10);
    auto splash_click = rex_monitor::StepMenuFocusServo(0.50f, 0.86f, true, true, false, 500);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_TITLE && cands.empty() && splash_click.buttons_or_mask == 0);

    clear_frame(10, 12, 18);     // Black autosave warning
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 11);
    auto save_click = rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, true, false, 950);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_TITLE && cands.empty() && save_click.buttons_or_mask == 0);

    // PLAY_BTN appears on Title Screen -> clicking sky is ignored; clicking PLAY_BTN -> MAIN_MENU
    clear_frame(90, 160, 220);
    fill_rect(0.15f, 0.05f, 0.85f, 0.35f, 180, 220, 250);
    fill_rect(0.395f, 0.815f, 0.605f, 0.915f, 40, 140, 220);  // Blue PLAY_BTN
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 12);
    auto title_miss = rex_monitor::StepMenuFocusServo(0.50f, 0.30f, true, true, false, 1000);
    TC_ASSERT(!title_miss.has_target && title_miss.buttons_or_mask == 0);
    auto title_click = rex_monitor::StepMenuFocusServo(0.50f, 0.86f, true, true, false, 1050);
    TC_ASSERT(title_click.has_target && std::strcmp(title_click.target_name, "PLAY_BTN") == 0 &&
              title_click.buttons_or_mask == 0x1000);
    draw_main_menu(2);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 13);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 1500);  // >= 450ms -> MAIN MENU
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU && cands.size() == 9);

    // Blue OK (A) Modal detection (dimmed footer bar + UI Blue OK button) & strict OK_BTN hitbox gating
    auto hover_store = rex_monitor::StepMenuFocusServo(0.57f, 0.65f, true, false, false, 1600);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU && hover_store.has_target &&
              std::strcmp(hover_store.target_name, "MENU BTN 2") == 0);

    auto store_click = rex_monitor::StepMenuFocusServo(0.57f, 0.65f, true, true, false, 1700);
    TC_ASSERT(store_click.buttons_or_mask == 0x1000);
    clear_frame(20, 20, 30);  // Dimmed footer (< 65 luma on both bottom corners)
    fill_rect(0.28f, 0.22f, 0.72f, 0.76f, 35, 130, 220);       // Modal blue body
    fill_rect(0.415f, 0.840f, 0.585f, 0.925f, 40, 140, 220);   // UI Blue OK (A) button
    fill_rect(0.535f, 0.850f, 0.578f, 0.915f, 40, 200, 75);    // Bright green (A) badge
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 14);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 2150);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MODAL_OK_POPUP && cands.size() == 1);
    auto ok_outside = rex_monitor::StepMenuFocusServo(0.10f, 0.15f, true, true, false, 2170);
    TC_ASSERT(!ok_outside.has_target && ok_outside.buttons_or_mask == 0);
    auto ok_inside = rex_monitor::StepMenuFocusServo(0.50f, 0.88f, true, true, false, 2200);
    TC_ASSERT(ok_inside.has_target && ok_inside.buttons_or_mask == 0x1000);
    draw_main_menu(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 15);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 2650);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU);
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 1 (title + modal ok) passed\n");

    // 2. HELP & OPTIONS + SETTINGS MENU (Count=7) round-trip
    auto opt_click = rex_monitor::StepMenuFocusServo(0.70f, 0.64f, true, true, false, 2700);
    TC_ASSERT(opt_click.buttons_or_mask == 0x1000);
    draw_help_options(0);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 16);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 3150);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_HELP_OPTIONS && cands.size() == 6);

    auto htp_click = rex_monitor::StepMenuFocusServo(0.46f, 0.35f, true, true, false, 3200);
    TC_ASSERT(htp_click.buttons_or_mask == 0x1000);
    clear_frame(45, 70, 95);
    add_bottom_bar();
    fill_rect(0.28f, 0.18f, 0.72f, 0.80f, 35, 120, 200);  // Info panel (no buttons/Accept)
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 160);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 3650);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_INFO_SUBMENU && cands.size() == 2);

    rex_monitor::NotifyMenuActionInput(0x2000, 3700);
    draw_help_options(1);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 17);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 4150);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_HELP_OPTIONS);

    auto set_open = rex_monitor::StepMenuFocusServo(0.46f, 0.46f, true, true, false, 4200);
    TC_ASSERT(set_open.buttons_or_mask == 0x1000);
    clear_frame(35, 50, 70);
    add_bottom_bar();
    fill_rect(0.22f, 0.12f, 0.78f, 0.86f, 35, 120, 205);       // Wide octagonal blue Settings frame
    fill_rect(0.380f, 0.355f, 0.630f, 0.435f, 240, 195, 30);    // SET_COLORBLIND highlighted
    fill_rect(0.285f, 0.468f, 0.745f, 0.542f, 40, 140, 220);    // SET_SOUND_VOL
    fill_rect(0.285f, 0.576f, 0.745f, 0.650f, 40, 140, 220);    // SET_MUSIC_VOL
    fill_rect(0.285f, 0.680f, 0.745f, 0.755f, 40, 140, 220);    // SET_SCREEN_SIZE
    fill_rect(0.415f, 0.770f, 0.585f, 0.848f, 40, 140, 220);    // SET_ACCEPT
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 18);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 4650);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_SETTINGS_MENU && cands.size() == 7);

    auto cb_click = rex_monitor::StepMenuFocusServo(0.50f, 0.39f, true, true, false, 4700);
    TC_ASSERT(cb_click.has_target && std::strcmp(cb_click.target_name, "SET_COLORBLIND") == 0 &&
              cb_click.buttons_or_mask == 0x1000);
    fill_rect(0.380f, 0.355f, 0.630f, 0.435f, 40, 140, 220);
    fill_rect(0.285f, 0.468f, 0.745f, 0.542f, 240, 195, 30);    // Highlight SET_SOUND_VOL
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 180);
    auto set_left = rex_monitor::StepMenuFocusServo(0.54f, 0.50f, true, true, false, 4800);
    TC_ASSERT(set_left.has_target && set_left.aligned && set_left.buttons_or_mask == 0x0004);
    auto set_right = rex_monitor::StepMenuFocusServo(0.68f, 0.50f, true, true, false, 4900);
    TC_ASSERT(set_right.has_target && set_right.aligned && set_right.buttons_or_mask == 0x0008);
    fill_rect(0.285f, 0.468f, 0.745f, 0.542f, 40, 140, 220);
    fill_rect(0.415f, 0.770f, 0.585f, 0.848f, 240, 195, 30);    // Highlight SET_ACCEPT
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 181);
    auto set_accept = rex_monitor::StepMenuFocusServo(0.50f, 0.81f, true, true, false, 5000);
    TC_ASSERT(set_accept.has_target && std::strcmp(set_accept.target_name, "SET_ACCEPT") == 0 &&
              set_accept.buttons_or_mask == 0x1000);
    draw_help_options(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 19);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 5450);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_HELP_OPTIONS);

    auto done_click = rex_monitor::StepMenuFocusServo(0.46f, 0.68f, true, true, false, 5500);
    TC_ASSERT(done_click.buttons_or_mask == 0x1000);
    draw_main_menu(0);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 20);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 5950);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MAIN_MENU);
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 2 (help + settings) passed\n");

    // 3. ADVENTURE (PEGGLE INSTITUTE vs MOUNTAIN HIGHS alignment + tightened hover zones)
    auto sp_click = rex_monitor::StepMenuFocusServo(0.55f, 0.27f, true, true, false, 6000);
    TC_ASSERT(sp_click.buttons_or_mask == 0x1000);

    // PEGGLE INSTITUTE: ADV_LEVELS [0.165..0.280], ADV_TRIALS [0.288..0.405], no ADV_PREV_WORLD, ADV_NEXT_WORLD >= 0.58
    clear_frame(110, 160, 130);
    add_bottom_bar();
    fill_rect(0.02f, 0.02f, 0.18f, 0.10f, 175, 100, 45);   // Wooden ADVENTURE sign
    fill_rect(0.41f, 0.46f, 0.45f, 0.68f, 40, 48, 60);     // Dark card border must NOT flip world 0 -> 1
    fill_rect(0.165f, 0.445f, 0.280f, 0.705f, 240, 195, 30);
    fill_rect(0.288f, 0.445f, 0.405f, 0.705f, 40, 140, 220);
    fill_rect(0.580f, 0.340f, 0.960f, 0.740f, 40, 125, 200);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 21);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 6450);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_ADVENTURE_CAROUSEL && cands.size() == 7 &&
              std::strcmp(cands[0].name, "ADV_LEVELS") == 0 && cands[0].x0 < 0.17f);
    // Hovering Bjorn (x=0.10) or dead zone before 0.58 (x=0.50) must NOT trigger scroll
    auto bjorn_hover = rex_monitor::StepMenuFocusServo(0.10f, 0.55f, true, false, false, 6460);
    auto mid_hover = rex_monitor::StepMenuFocusServo(0.50f, 0.55f, true, false, false, 6470);
    TC_ASSERT(!bjorn_hover.has_target && bjorn_hover.buttons_or_mask == 0 &&
              !mid_hover.has_target && mid_hover.buttons_or_mask == 0);

    // Hover ADV_NEXT_WORLD -> 2 steps on entry, cooldown < 0.65s, repeats at >= 0.65s
    auto nw_1 = rex_monitor::StepMenuFocusServo(0.75f, 0.55f, true, false, false, 6500);
    clear_frame(165, 205, 185);
    add_bottom_bar();
    fill_rect(0.02f, 0.02f, 0.18f, 0.10f, 175, 100, 45);
    fill_rect(0.165f, 0.445f, 0.278f, 0.705f, 40, 140, 220);
    fill_rect(0.285f, 0.445f, 0.402f, 0.705f, 240, 195, 30);
    fill_rect(0.580f, 0.340f, 0.960f, 0.740f, 40, 125, 200);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 200);
    auto nw_2 = rex_monitor::StepMenuFocusServo(0.75f, 0.55f, true, false, false, 6600);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 201);
    auto nw_wait = rex_monitor::StepMenuFocusServo(0.75f, 0.55f, true, false, false, 7000);
    auto nw_rep = rex_monitor::StepMenuFocusServo(0.75f, 0.55f, true, false, false, 7260);
    TC_ASSERT(nw_1.buttons_or_mask == 0x0008 && nw_2.buttons_or_mask == 0x0008 &&
              nw_wait.buttons_or_mask == 0 && nw_rep.buttons_or_mask == 0x0008);

    // CELESTIAL REALM (no right card in [0.60..0.92, 0.45..0.70]): Count=5 without ADV_NEXT_WORLD
    clear_frame(110, 160, 130);
    add_bottom_bar();
    fill_rect(0.02f, 0.02f, 0.18f, 0.10f, 175, 100, 45);
    fill_rect(0.228f, 0.445f, 0.342f, 0.705f, 240, 195, 30);
    fill_rect(0.348f, 0.445f, 0.462f, 0.705f, 40, 140, 220);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 202);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_ADVENTURE_CAROUSEL && cands.size() == 5 &&
              std::strcmp(cands[0].name, "ADV_PREV_WORLD") == 0);
    auto cel_next_miss = rex_monitor::StepMenuFocusServo(0.75f, 0.55f, true, true, false, 7320);
    TC_ASSERT(!cel_next_miss.has_target && cel_next_miss.buttons_or_mask == 0);
    auto cel_prev = rex_monitor::StepMenuFocusServo(0.10f, 0.55f, true, false, false, 7420);
    TC_ASSERT(cel_prev.has_target && std::strcmp(cel_prev.target_name, "ADV_PREV_WORLD") == 0 &&
              cel_prev.buttons_or_mask == 0x0004);

    // Slide completes to MOUNTAIN HIGHS ([0.228..0.342] & [0.348..0.462]) -> Count=6 + deadzone gap [0.155..0.228]
    fill_rect(0.580f, 0.340f, 0.960f, 0.740f, 40, 125, 200);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 22);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_ADVENTURE_CAROUSEL && cands.size() == 8 &&
              std::strcmp(cands[0].name, "ADV_PREV_WORLD") == 0);
    TC_ASSERT(std::strcmp(cands[4].name, "ADV_NEXT_LEVELS") == 0 &&
              cands[4].x0 > 0.77f && cands[4].x0 < 0.82f && cands[4].x1 > 0.82f);
    TC_ASSERT(std::strcmp(cands[5].name, "ADV_NEXT_TRIALS") == 0 &&
              cands[5].x0 < 0.94f && cands[5].x1 > 0.94f);
    auto gap_hover = rex_monitor::StepMenuFocusServo(0.18f, 0.55f, true, false, false, 7520);
    TC_ASSERT(!gap_hover.has_target && gap_hover.buttons_or_mask == 0);
    auto pw_click = rex_monitor::StepMenuFocusServo(0.10f, 0.55f, true, true, false, 7630);
    TC_ASSERT(pw_click.has_target && std::strcmp(pw_click.target_name, "ADV_PREV_WORLD") == 0 &&
              pw_click.buttons_or_mask == 0x0004);

    // Click MOUNTAIN HIGHS ADV_LEVELS -> LEVEL_SELECT
    auto adv_go = rex_monitor::StepMenuFocusServo(0.28f, 0.55f, true, true, false, 7720);
    TC_ASSERT(adv_go.has_target && std::strcmp(adv_go.target_name, "ADV_LEVELS") == 0 &&
              adv_go.buttons_or_mask == 0x1000);
    clear_frame(95, 165, 225);
    add_bottom_bar();
    fill_rect(0.20f, 0.14f, 0.80f, 0.84f, 35, 125, 200);
    static constexpr struct { float x0, y0, x1, y1; } kHexRects[10] = {
      {0.212f, 0.148f, 0.280f, 0.264f}, {0.248f, 0.274f, 0.326f, 0.390f},
      {0.320f, 0.195f, 0.394f, 0.310f}, {0.362f, 0.308f, 0.436f, 0.422f},
      {0.438f, 0.248f, 0.512f, 0.362f}, {0.514f, 0.190f, 0.588f, 0.304f},
      {0.548f, 0.306f, 0.624f, 0.420f}, {0.626f, 0.246f, 0.700f, 0.360f},
      {0.702f, 0.178f, 0.774f, 0.292f}, {0.744f, 0.282f, 0.818f, 0.396f},
    };
    for (int h = 0; h < 10; ++h) {
      const auto& r = kHexRects[h];
      if (h == 4) fill_rect(r.x0, r.y0, r.x1, r.y1, 245, 200, 30);      // Bright yellow HEX_5
      else if (h == 1) fill_rect(r.x0, r.y0, r.x1, r.y1, 45, 50, 58);   // Locked grey padlock HEX_2
      else fill_rect(r.x0, r.y0, r.x1, r.y1, 32, 95, 130);              // Unlocked dark teal pegboard
    }
    fill_rect(0.225f, 0.165f, 0.265f, 0.245f, 240, 245, 250); // White waterfall inside HEX_1
    fill_rect(0.235f, 0.425f, 0.765f, 0.765f, 25, 80, 115);   // PLAY_PREVIEW
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 23);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 8180);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_LEVEL_SELECT && cands.size() == 13);
    for (int node = 0; node < 10; ++node) {
      TC_ASSERT(cands[node].row == 0 && cands[node].col == node &&
                std::strncmp(cands[node].name, "HEX_", 4) == 0);
    }
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 3 (adventure carousel) passed\n");

    // 4. LEVEL_SELECT: strict grey padlock blocks HEX_2; dark teal unlocked HEX_2..4 step on 0.1s hover despite HEX_1 waterfall
    TC_ASSERT(st.hl_col == 0);
    auto hex_locked = rex_monitor::StepMenuFocusServo(0.304f, 0.310f, true, false, false, 8200);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.hl_col == 0 && hex_locked.buttons_or_mask == 0);

    // Unlock HEX_2 with dark teal (avg_r=32 < 90, avg_b - avg_r=98 > 25) and hover-step to HEX_4 every 0.1s
    fill_rect(kHexRects[1].x0, kHexRects[1].y0, kHexRects[1].x1, kHexRects[1].y1, 32, 95, 130);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 24);
    auto h_step1 = rex_monitor::StepMenuFocusServo(0.399f, 0.365f, true, false, false, 8300);
    auto h_step2 = rex_monitor::StepMenuFocusServo(0.399f, 0.365f, true, false, false, 8400);
    auto h_step3 = rex_monitor::StepMenuFocusServo(0.399f, 0.365f, true, false, false, 8500);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(h_step1.buttons_or_mask == 0x0008 && h_step2.buttons_or_mask == 0x0008 &&
              h_step3.buttons_or_mask == 0x0008 && st.hl_col == 3);
    auto preview_click = rex_monitor::StepMenuFocusServo(0.50f, 0.60f, true, true, false, 8520);
    TC_ASSERT(preview_click.has_target && preview_click.buttons_or_mask == 0x1000);

    clear_frame(60, 100, 130);
    add_bottom_bar();
    fill_rect(0.262f, 0.905f, 0.422f, 0.978f, 40, 140, 220);  // CHANGE_COSTUME (Y)
    fill_rect(0.33f, 0.33f, 0.89f, 0.82f, 55, 135, 205);      // Flat mid-blue panel
    fill_rect(0.352f, 0.365f, 0.428f, 0.572f, 245, 240, 230); // Bright Bjorn portrait inside Row 0 col 0
    fill_rect(0.58f, 0.61f, 0.64f, 0.77f, 245, 245, 245);     // Bright `?` art inside MASTER_RANDOM
    fill_rect(0.572f, 0.334f, 0.648f, 0.352f, 245, 245, 245); // Expanded outer top strip on MASTER_2
    fill_rect(0.572f, 0.582f, 0.648f, 0.598f, 245, 245, 245); // Expanded outer bottom strip on MASTER_2
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 26);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 9000);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MASTER_SELECT && cands.size() == 9);
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 4 (level select hex) passed\n");

    // 4b. Unbeaten Level -> Intro / Jeffrey Speech Bubble -> SCREEN_GAMEPLAY (never MASTER_SELECT!)
    {
      clear_frame(95, 165, 225);
      add_bottom_bar();
      fill_rect(0.235f, 0.425f, 0.765f, 0.765f, 25, 80, 115);
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 2600);
      rex_monitor::SetScreenForTest(SCREEN_LEVEL_SELECT);
      auto unb_click = rex_monitor::StepMenuFocusServo(0.50f, 0.60f, true, true, false, 9010);
      TC_ASSERT(unb_click.buttons_or_mask == 0x1000);
      // Level intro + Jeffrey speech bubble (no bottom bar, green/blue board + (A) button)
      clear_frame(55, 130, 75);
      fill_rect(0.70f, 0.59f, 0.75f, 0.67f, 40, 200, 70);
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 2601);
      rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 9470);
      rex_monitor::GetScreenWatcherState(st, cands);
      TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());
      auto bubble_a = rex_monitor::StepMenuFocusServo(0.72f, 0.63f, true, true, false, 9480);
      TC_ASSERT(bubble_a.buttons_or_mask == 0x1000);

      // Even if state starts on MASTER_SELECT, missing bottom bar auto-heals to SCREEN_GAMEPLAY
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 2602);
      rex_monitor::SetScreenForTest(SCREEN_MASTER_SELECT);
      rex_monitor::GetScreenWatcherState(st, cands);
      TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());

      // Restore MASTER_SELECT frame for Section 5
      clear_frame(60, 100, 130);
      add_bottom_bar();
      fill_rect(0.262f, 0.905f, 0.422f, 0.978f, 40, 140, 220);
      fill_rect(0.33f, 0.33f, 0.89f, 0.82f, 55, 135, 205);
      fill_rect(0.352f, 0.365f, 0.428f, 0.572f, 245, 240, 230);
      fill_rect(0.58f, 0.61f, 0.64f, 0.77f, 245, 245, 245);
      fill_rect(0.572f, 0.334f, 0.648f, 0.352f, 245, 245, 245);
      fill_rect(0.572f, 0.582f, 0.648f, 0.598f, 245, 245, 245);
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 2603);
      rex_monitor::SetScreenForTest(SCREEN_MASTER_SELECT);
    }

    // 5. MASTER_SELECT: bright Bjorn interior & `?` inside MASTER_RANDOM must NOT steal HL from Jeffrey/Berg
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MASTER_SELECT && st.hl_row == 0 && st.hl_col == 2);

    // Step left from Berg (2) -> Jeffrey (1); Bjorn interior must NOT reset HL to 0
    auto ms_to_jeffrey = rex_monitor::StepMenuFocusServo(0.50f, 0.47f, true, false, false, 9500);
    TC_ASSERT(ms_to_jeffrey.buttons_or_mask == 0x0004);
    fill_rect(0.572f, 0.334f, 0.648f, 0.352f, 55, 135, 205);
    fill_rect(0.572f, 0.582f, 0.648f, 0.598f, 55, 135, 205);
    fill_rect(0.462f, 0.334f, 0.538f, 0.352f, 245, 245, 245); // Expanded outer top strip on MASTER_1
    fill_rect(0.462f, 0.582f, 0.538f, 0.598f, 245, 245, 245); // Expanded outer bottom strip on MASTER_1
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 260);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.hl_row == 0 && st.hl_col == 1);

    // Step onto MASTER_RANDOM and exit cleanly upward
    fill_rect(0.462f, 0.334f, 0.538f, 0.352f, 55, 135, 205);
    fill_rect(0.462f, 0.582f, 0.538f, 0.598f, 55, 135, 205);
    fill_rect(0.572f, 0.798f, 0.648f, 0.814f, 245, 245, 245); // Expanded downward on MASTER_RANDOM
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 27);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.hl_row == 1 && st.hl_col == 2);
    auto ms_exit_up = rex_monitor::StepMenuFocusServo(0.39f, 0.47f, true, false, false, 9650);
    TC_ASSERT(ms_exit_up.buttons_or_mask == 0x0001);

    // Y Costume opens Blue OK (A) modal -> OK_BTN returns to MASTER_SELECT -> MASTER_2 -> GAMEPLAY
    fill_rect(0.572f, 0.798f, 0.648f, 0.814f, 55, 135, 205);
    fill_rect(0.572f, 0.334f, 0.648f, 0.352f, 245, 245, 245);
    fill_rect(0.572f, 0.582f, 0.648f, 0.598f, 245, 245, 245);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 28);
    auto y_click = rex_monitor::StepMenuFocusServo(0.34f, 0.93f, true, true, false, 9700);
    TC_ASSERT(y_click.has_target && y_click.buttons_or_mask == 0x8000);
    clear_frame(15, 20, 30);
    fill_rect(0.30f, 0.24f, 0.70f, 0.75f, 35, 130, 220);      // Modal blue body
    fill_rect(0.415f, 0.840f, 0.585f, 0.925f, 40, 140, 220);  // Blue OK (A)
    fill_rect(0.535f, 0.850f, 0.578f, 0.915f, 40, 200, 75);   // Bright green (A) badge
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 29);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 10200);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MODAL_OK_POPUP);
    rex_monitor::StepMenuFocusServo(0.50f, 0.88f, true, true, false, 10300);
    clear_frame(60, 100, 130);
    add_bottom_bar();
    fill_rect(0.262f, 0.905f, 0.422f, 0.978f, 40, 140, 220);
    fill_rect(0.33f, 0.33f, 0.89f, 0.82f, 55, 135, 205);
    fill_rect(0.572f, 0.334f, 0.648f, 0.352f, 245, 245, 245);
    fill_rect(0.572f, 0.582f, 0.648f, 0.598f, 245, 245, 245);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 30);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 10800);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MASTER_SELECT);

    auto m2_click = rex_monitor::StepMenuFocusServo(0.61f, 0.47f, true, true, false, 10900);
    TC_ASSERT(m2_click.has_target && m2_click.buttons_or_mask == 0x1000);
    clear_frame(55, 130, 75);  // Active gameplay board (no bottom bar)
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 300);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 11400);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 5 (master select) passed\n");

    // 6. GAMEPLAY -> PAUSE MENU -> OPTIONS -> PAUSE MENU -> RESUME -> GAMEPLAY
    clear_frame(40, 90, 50);
    fill_rect(0.01f, 0.20f, 0.13f, 0.80f, 30, 120, 140);
    fill_rect(0.89f, 0.20f, 0.99f, 0.80f, 30, 120, 140);
    fill_rect(0.31f, 0.15f, 0.60f, 0.75f, 35, 120, 200);
    fill_rect(0.35f, 0.18f, 0.57f, 0.26f, 40, 140, 220);
    fill_rect(0.35f, 0.28f, 0.57f, 0.36f, 40, 140, 220);
    fill_rect(0.35f, 0.38f, 0.57f, 0.46f, 240, 195, 30);
    fill_rect(0.35f, 0.48f, 0.57f, 0.56f, 40, 140, 220);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 31);
    rex_monitor::NotifyMenuActionInput(0x0010, 11500);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 12000);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_PAUSE_MENU && cands.size() == 4 && st.hl_row == 2);

    auto p_opt = rex_monitor::StepMenuFocusServo(0.46f, 0.42f, true, true, false, 12100);
    TC_ASSERT(p_opt.buttons_or_mask == 0x1000);
    draw_help_options(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 32);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 12600);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_HELP_OPTIONS);

    auto p_done = rex_monitor::StepMenuFocusServo(0.46f, 0.68f, true, true, false, 12700);
    TC_ASSERT(p_done.buttons_or_mask == 0x1000);
    clear_frame(40, 90, 50);
    fill_rect(0.31f, 0.15f, 0.60f, 0.75f, 35, 120, 200);
    fill_rect(0.35f, 0.18f, 0.57f, 0.26f, 240, 195, 30);
    fill_rect(0.35f, 0.28f, 0.57f, 0.36f, 40, 140, 220);
    fill_rect(0.35f, 0.38f, 0.57f, 0.46f, 40, 140, 220);
    fill_rect(0.35f, 0.48f, 0.57f, 0.56f, 40, 140, 220);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 33);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 13200);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_PAUSE_MENU && cands.size() == 4);

    auto p_res = rex_monitor::StepMenuFocusServo(0.46f, 0.22f, true, true, false, 13300);
    TC_ASSERT(p_res.buttons_or_mask == 0x1000);
    clear_frame(55, 130, 75);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 330);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 13800);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 6 (pause menu) passed\n");

    // 7. MULTIPLAYER -> MP_MODE_SELECT + LOCAL LOBBY (Count=13 + RB) + MODAL YES/NO + Delayed Modal + Title Heal
    draw_mp_menu(0);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 340);
    rex_monitor::SetScreenForTest(SCREEN_MULTIPLAYER_MENU);
    auto qm_click = rex_monitor::StepMenuFocusServo(0.55f, 0.25f, true, true, false, 13850);
    TC_ASSERT(qm_click.has_target && std::strcmp(qm_click.target_name, "MP_QUICK_MATCH") == 0 &&
              qm_click.buttons_or_mask == 0x1000);
    clear_frame(95, 165, 225);
    add_bottom_bar();
    fill_rect(0.395f, 0.275f, 0.715f, 0.435f, 240, 195, 30);   // MP_MODE_PEG_PARTY
    fill_rect(0.410f, 0.455f, 0.695f, 0.610f, 40, 140, 220);   // MP_MODE_DUEL
    fill_rect(0.450f, 0.700f, 0.680f, 0.820f, 55, 155, 65);    // Open green valley
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 341);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 14350);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MP_MODE_SELECT && cands.size() == 4);
    auto qm_back = rex_monitor::StepMenuFocusServo(0.09f, 0.93f, true, true, false, 14400);
    TC_ASSERT(qm_back.buttons_or_mask == 0x2000);

    draw_mp_menu(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 342);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 14900);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MULTIPLAYER_MENU);

    auto ld_click = rex_monitor::StepMenuFocusServo(0.55f, 0.76f, true, true, false, 15000);
    TC_ASSERT(ld_click.has_target && std::strcmp(ld_click.target_name, "MP_LOCAL_DUEL") == 0 &&
              ld_click.buttons_or_mask == 0x1000);
    auto draw_local_lobby = [&]() {
      clear_frame(65, 110, 145);
      add_bottom_bar();
      fill_rect(0.262f, 0.905f, 0.422f, 0.978f, 40, 140, 220);  // CHANGE_COSTUME (Y)
      fill_rect(0.860f, 0.150f, 0.980f, 0.750f, 35, 200, 55);   // Green P2 pillar
      fill_rect(0.408f, 0.045f, 0.498f, 0.265f, 240, 195, 30);  // LOBBY_MASTER_2 highlighted
      fill_rect(0.270f, 0.365f, 0.515f, 0.415f, 40, 140, 220);  // LOBBY_MODE
      fill_rect(0.270f, 0.430f, 0.515f, 0.480f, 40, 140, 220);  // LOBBY_LEVEL
      fill_rect(0.270f, 0.495f, 0.515f, 0.545f, 40, 140, 220);  // LOBBY_SHOT_CLOCK
      fill_rect(0.405f, 0.565f, 0.585f, 0.625f, 40, 140, 220);  // LOBBY_SETTINGS_RB
    };
    draw_local_lobby();
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 343);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 15500);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MP_LOCAL_LOBBY && cands.size() == 13 &&
              std::strcmp(cands[0].name, "LOBBY_MASTER_0 (Bjorn)") == 0 &&
              std::strcmp(cands[9].name, "LOBBY_SETTINGS_RB") == 0 &&
              std::strcmp(cands[11].name, "CHANGE_COSTUME (Y)") == 0);
    // Hovering LOBBY_LEVEL (row 2, col 0) from LOBBY_MASTER_2 (row 0, col 2) steps DPAD_DOWN first
    auto ld_down = rex_monitor::StepMenuFocusServo(0.39f, 0.455f, true, false, false, 15600);
    TC_ASSERT(ld_down.has_target && std::strcmp(ld_down.target_name, "LOBBY_LEVEL") == 0 &&
              ld_down.buttons_or_mask == 0x0002);
    auto ld_rb = rex_monitor::StepMenuFocusServo(0.49f, 0.59f, true, true, false, 15700);
    TC_ASSERT(ld_rb.has_target && std::strcmp(ld_rb.target_name, "LOBBY_SETTINGS_RB") == 0 &&
              ld_rb.buttons_or_mask == 0x0200);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 16200);

    auto ld_back = rex_monitor::StepMenuFocusServo(0.09f, 0.93f, true, true, false, 16250);
    TC_ASSERT(ld_back.buttons_or_mask == 0x2000);
    // Pressing BACK in Local Duel opens "Are you sure you want to leave?" (MODAL_CANCEL_B / MODAL_OK_A).
    auto draw_modal_yesno = [&]() {
      clear_frame(15, 20, 30);
      fill_rect(0.32f, 0.28f, 0.68f, 0.72f, 35, 130, 220);
      fill_rect(0.250f, 0.840f, 0.430f, 0.925f, 40, 140, 220);
      fill_rect(0.262f, 0.850f, 0.302f, 0.908f, 200, 35, 35);   // Red (B) badge
      fill_rect(0.570f, 0.840f, 0.750f, 0.925f, 40, 140, 220);
      fill_rect(0.692f, 0.850f, 0.734f, 0.908f, 40, 200, 75);   // Green (A) badge
    };
    draw_modal_yesno();
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 345);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 16750);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MODAL_YES_NO && cands.size() == 2 &&
              std::strcmp(cands[0].name, "MODAL_CANCEL_B") == 0 &&
              std::strcmp(cands[1].name, "MODAL_OK_A") == 0);
    auto ld_cancel = rex_monitor::StepMenuFocusServo(0.340f, 0.880f, true, true, false, 16780);
    TC_ASSERT(ld_cancel.buttons_or_mask == 0x2000 &&
              std::strcmp(ld_cancel.target_name, "MODAL_CANCEL_B") == 0);
    draw_local_lobby();
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 346);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 17250);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MP_LOCAL_LOBBY);

    auto ld_back2 = rex_monitor::StepMenuFocusServo(0.09f, 0.93f, true, true, false, 17300);
    TC_ASSERT(ld_back2.buttons_or_mask == 0x2000);
    draw_modal_yesno();
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 347);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 17800);
    auto ld_ok = rex_monitor::StepMenuFocusServo(0.650f, 0.878f, true, true, false, 17830);
    TC_ASSERT(ld_ok.buttons_or_mask == 0x1000 && std::strcmp(ld_ok.target_name, "MODAL_OK_A") == 0);
    draw_mp_menu(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 348);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 18300);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MULTIPLAYER_MENU);

    // Rule B Trigger 2: 2 consecutive 0.1s ticks of structural flag change re-classifies without a click
    clear_frame(55, 130, 75);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 3480);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 18400);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MULTIPLAYER_MENU);  // 1 tick does not flip yet
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 3481);
    rex_monitor::StepMenuFocusServo(0.15f, 0.50f, true, false, false, 18500);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());  // 2 consecutive ticks -> GAMEPLAY
    draw_mp_menu(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 3482);
    rex_monitor::SetScreenForTest(SCREEN_MULTIPLAYER_MENU);

    // Delayed Xbox Live MODAL OK popup (no recent click) auto-enters and auto-exits when footer brightens
    clear_frame(15, 20, 30);
    fill_rect(0.32f, 0.28f, 0.68f, 0.72f, 35, 130, 220);
    fill_rect(0.415f, 0.840f, 0.585f, 0.925f, 40, 140, 220);
    fill_rect(0.535f, 0.850f, 0.578f, 0.915f, 40, 200, 75);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 35);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MODAL_OK_POPUP && cands.size() == 1);
    draw_mp_menu(3);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 36);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_MULTIPLAYER_MENU);

    // Full-screen white fade blocks clicks; 2 consecutive Title ticks heal desynced state back to SCREEN_TITLE
    clear_frame(240, 240, 240);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 37);
    auto fade_click = rex_monitor::StepMenuFocusServo(0.50f, 0.93f, true, true, false, 18600);
    TC_ASSERT(fade_click.buttons_or_mask == 0);
    clear_frame(90, 160, 220);
    fill_rect(0.10f, 0.15f, 0.30f, 0.45f, 180, 220, 250);  // Bright sky
    fill_rect(0.18f, 0.92f, 0.38f, 0.98f, 195, 150, 210);  // Left pink/lavender cloud
    fill_rect(0.62f, 0.92f, 0.82f, 0.98f, 195, 150, 210);  // Right pink/lavender cloud
    fill_rect(0.395f, 0.815f, 0.605f, 0.915f, 40, 140, 220);  // Blue PLAY_BTN
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 38);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 18700);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 39);
    rex_monitor::StepMenuFocusServo(0.50f, 0.50f, true, false, false, 18850);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_TITLE && cands.size() == 1);
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 7 (multiplayer + fade + title heal) passed\n");

    // 8. Pause Menu 0.1s vertical hover step, Visual Balljector guide dots, Deadzone stick, 30Hz dt
    clear_frame(40, 90, 50);
    fill_rect(0.01f, 0.20f, 0.13f, 0.80f, 30, 120, 140);
    fill_rect(0.89f, 0.20f, 0.99f, 0.80f, 30, 120, 140);
    fill_rect(0.31f, 0.15f, 0.60f, 0.75f, 35, 120, 200);
    fill_rect(0.35f, 0.18f, 0.57f, 0.26f, 240, 195, 30);
    fill_rect(0.35f, 0.28f, 0.57f, 0.36f, 40, 140, 220);
    fill_rect(0.35f, 0.38f, 0.57f, 0.46f, 40, 140, 220);
    fill_rect(0.35f, 0.48f, 0.57f, 0.56f, 40, 140, 220);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 40);
    rex_monitor::SetScreenForTest(SCREEN_PAUSE_MENU);
    auto pm_dn1 = rex_monitor::StepMenuFocusServo(0.46f, 0.42f, true, false, false, 19000);
    // Game moves gold highlight to Row 1 (PAUSE_RESTART), then Row 2 (PAUSE_OPTIONS)
    fill_rect(0.35f, 0.18f, 0.57f, 0.26f, 40, 140, 220);
    fill_rect(0.35f, 0.28f, 0.57f, 0.36f, 240, 195, 30);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 41);
    auto pm_dn2 = rex_monitor::StepMenuFocusServo(0.46f, 0.42f, true, false, false, 19100);
    fill_rect(0.35f, 0.28f, 0.57f, 0.36f, 40, 140, 220);
    fill_rect(0.35f, 0.38f, 0.57f, 0.46f, 240, 195, 30);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 42);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(pm_dn1.buttons_or_mask == 0x0002 && pm_dn2.buttons_or_mask == 0x0002 &&
              st.hl_row == 2);
    auto pm_up1 = rex_monitor::StepMenuFocusServo(0.46f, 0.22f, true, false, false, 19200);
    TC_ASSERT(pm_up1.buttons_or_mask == 0x0001);

    // Visual Balljector dot centroid on cyan sky background (175, 239, 255)
    clear_frame(175, 239, 255);
    float sky_angle = 0.0f;
    uint32_t sky_dots = 0;
    TC_ASSERT(!rex_monitor::MeasureVisualTurretAngleFromPixels(frame.data(), W, H, sky_angle,
                                                               &sky_dots) &&
              sky_dots == 0);
    const float test_angle = 0.45f;
    for (float rad = 60.0f; rad <= 140.0f; rad += 12.0f) {
      const float gx = 741.0f + std::sin(test_angle) * rad;
      const float gy = 45.0f + std::cos(test_angle) * rad;
      const float nu = gx / 1280.0f, nv = gy / 720.0f;
      fill_rect(nu - 0.005f, nv - 0.008f, nu + 0.005f, nv + 0.008f, 206, 137, 226);
    }
    float meas_angle = 0.0f;
    uint32_t meas_dots = 0;
    TC_ASSERT(rex_monitor::MeasureVisualTurretAngleFromPixels(frame.data(), W, H, meas_angle,
                                                              &meas_dots) &&
              meas_dots >= 4 && std::fabs(meas_angle - test_angle) < 0.06f);

    int16_t dz_lx = 0;
    uint8_t dz_lt = 0;
    ComputeDeadzoneCompensatedStick(0.002f, dz_lx, dz_lt);
    TC_ASSERT(dz_lx == 0 && dz_lt == 0);
    ComputeDeadzoneCompensatedStick(0.020f, dz_lx, dz_lt);
    TC_ASSERT(dz_lt == 255 && dz_lx > 7849);
    ComputeDeadzoneCompensatedStick(-0.300f, dz_lx, dz_lt);
    TC_ASSERT(dz_lt == 0 && dz_lx < -25000);
    TC_ASSERT(kFpsPresets[kFps30].dt_sec <= 0.017f);
    TC_ASSERT(kFpsPresets[kFps40].hz == 40);
    TC_ASSERT(kFpsPresets[kFps40].dt_sec <= 0.017f);
    TC_ASSERT(kFpsPresets[kFps60].dt_sec <= 0.017f);
    TC_ASSERT(kFpsPresets[kFps120].dt_sec <= 0.017f);
    TC_ASSERT(kFpsPresets[kFps144].dt_sec <= 0.017f);
    TC_ASSERT(kFps120 == 3 && kFps144 == 4 && kFps40 == 6);
    TC_ASSERT(kLimiterMatchTargetHz == 0 && kLimiterUncapped == 1);
    TC_ASSERT(StepFpsPresetIndex(kFps40, 1) == kFps60);
    TC_ASSERT(StepFpsPresetIndex(kFps60, -1) == kFps40);
#if REX_PLATFORM_IOS
    TC_ASSERT(StepFpsPresetIndex(kFps60, 1) == kFps30);
    TC_ASSERT(TargetFpsIndexFromHz(30) == kFps30);
    TC_ASSERT(TargetFpsIndexFromHz(144) == kFps60);
#else
    TC_ASSERT(StepFpsPresetIndex(kFps120, 1) == kFps144);
    TC_ASSERT(TargetFpsIndexFromHz(120) == kFps120);
    TC_ASSERT(TargetFpsIndexFromHz(144) == kFps144);
#endif
    TC_ASSERT(TargetFpsIndexFromHz(40) == kFps40);
    TC_ASSERT(TargetFpsIndexFromHz(60) == kFps60);
    TC_ASSERT(QpcTicksToNs(10'000'000LL, 10'000'000LL) == 1'000'000'000LL);
    TC_ASSERT(QpcTicksToNs(166'667LL, 10'000'000LL) == 16'666'700LL);
    TC_ASSERT(AdvanceGuestHookDeadlineNs(100'000'000LL, 100'050'000LL) ==
              100'000'000LL + kGuestHookIntervalNs);
    TC_ASSERT(AdvanceGuestHookDeadlineNs(100'000'000LL, 120'000'000LL) ==
              120'000'000LL + kGuestHookIntervalNs);
    TC_ASSERT(ClampGuestHookSleepNs(-5) == 0 &&
              ClampGuestHookSleepNs(100'000'000LL) == 33'000'000LL);
    {
      int64_t acc = 0;
      TC_ASSERT(!StepFixedSimAccumulator(kGuestHookIntervalNs, acc) && acc == 0);
      TC_ASSERT(!StepFixedSimAccumulator(29'000'000LL, acc));
      TC_ASSERT(!StepFixedSimAccumulator(16'666'667LL, acc));
      acc = 0;
      TC_ASSERT(!StepFixedSimAccumulator(25'000'000LL, acc));
      TC_ASSERT(StepFixedSimAccumulator(25'000'000LL, acc));
      TC_ASSERT(!StepFixedSimAccumulator(25'000'000LL, acc));
      TC_ASSERT(StepFixedSimAccumulator(25'000'000LL, acc) && acc <= 16 && acc >= -16);
      acc = 0;
      TC_ASSERT(StepFixedSimAccumulator(33'333'334LL, acc) && acc == 0);
      TC_ASSERT(StepFixedSimAccumulator(100'000'000LL, acc));
      TC_ASSERT(acc == 50'000'000LL - 2 * kGuestHookIntervalNs);
    }
    // 9. Mountain Highs ice-blue card glass & animated-motion click unblocking regression check
    {
      clear_frame(70, 120, 60);
      add_bottom_bar();
      fill_rect(0.165f, 0.450f, 0.225f, 0.680f, 125, 175, 225);  // Berg ice-blue glass (IsUiBlue, NOT IsButtonBlue)
      fill_rect(0.228f, 0.495f, 0.342f, 0.640f, 245, 200, 30);   // Bright yellow LEVELS button (Mountain Highs)
      fill_rect(0.348f, 0.495f, 0.462f, 0.640f, 45, 50, 58);     // Locked TRIALS button
      fill_rect(0.580f, 0.340f, 0.960f, 0.740f, 40, 125, 200);   // Next world right card (not Celestial)
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 50);
      rex_monitor::SetScreenForTest(SCREEN_ADVENTURE_CAROUSEL);
      rex_monitor::GetScreenWatcherState(st, cands);
      TC_ASSERT(st.screen_id == SCREEN_ADVENTURE_CAROUSEL && cands.size() == 8 &&
                std::strcmp(cands[1].name, "ADV_LEVELS") == 0);
      auto mh_click = rex_monitor::StepMenuFocusServo(0.310f, 0.570f, true, true, false, 20000);
      TC_ASSERT(mh_click.has_target && std::strcmp(mh_click.target_name, "ADV_LEVELS") == 0 &&
                mh_click.buttons_or_mask == 0x1000);
      // Heavy >12% particle motion during transition: must still settle & unblock before 1.5s-3.5s
      fill_rect(0.05f, 0.05f, 0.45f, 0.45f, 240, 240, 240);
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 51);
      auto mh_after = rex_monitor::StepMenuFocusServo(0.500f, 0.600f, true, true, false, 20850);
      TC_ASSERT(mh_after.buttons_or_mask == 0x1000);
      if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 9 (Mountain Highs + settle unblock) passed\n");
    }
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 8 (pause hover + visual turret + deadzone) passed\n");
    rex_monitor::ClearTestState();
    clear_frame(60, 100, 130);
    add_bottom_bar();
    fill_rect(0.262f, 0.905f, 0.422f, 0.978f, 40, 140, 220);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 52);
    rex_monitor::SetScreenForTest(SCREEN_MASTER_SELECT);
    for (int count : {6, 8}) {
      for (int slot = 0; slot < count; ++slot) {
        rex_monitor::SetMasterSlotForTest(count, slot);
        rex_monitor::GetScreenWatcherState(st, cands);
        TC_ASSERT(cands.size() == size_t(count + 3) && st.has_highlight);
        TC_ASSERT(st.hl_row == (slot >= 5) && st.hl_col == (slot < 5 ? slot : count == 6 ? 2 : slot - 4));
        TC_ASSERT(std::strcmp(st.hl_name, cands[slot].name) == 0);
        const auto hover = rex_monitor::StepMenuFocusServo(cands[slot].cu, cands[slot].cv,
                                                          true, false, false, 22000 + slot * 250);
        TC_ASSERT(hover.aligned && hover.buttons_or_mask == 0);
      }
    }
    // Only Random accepts Up. Both extra masters take the same navigation
    // path as the top five, despite being drawn on the bottom row.
    for (int slot : {5, 6}) {
      rex_monitor::SetMasterSlotForTest(8, slot);
      rex_monitor::GetScreenWatcherState(st, cands);
      auto next = rex_monitor::StepMenuFocusServo(cands[slot + 1].cu, cands[slot + 1].cv,
                                                  true, true, false, 24000 + (slot - 5) * 300);
      TC_ASSERT(next.buttons_or_mask == 0x0002 && !next.aligned);
    }
    rex_monitor::SetMasterSlotForTest(8, 7);
    auto to_windy = rex_monitor::StepMenuFocusServo(0.46f, 0.69f, true, true, false, 24600);
    TC_ASSERT(to_windy.buttons_or_mask == 0x0001 && !to_windy.aligned);
    rex_monitor::SetMasterSlotForTest(8, 5);
    auto confirm = rex_monitor::StepMenuFocusServo(0.46f, 0.69f, true, false, false, 24900);
    TC_ASSERT(confirm.buttons_or_mask == 0x1000 && confirm.aligned);
    rex_monitor::SetScreenForTest(SCREEN_MASTER_SELECT);
    auto costume = rex_monitor::StepMenuFocusServo(0.33f, 0.94f, true, true, false, 25000);
    TC_ASSERT(costume.buttons_or_mask == 0x8000);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(cands.empty() && st.in_transition && !st.has_target);
    rex_monitor::ClearTestState();
    // Locked Celestial beside Hollow, then Hollow beside Jimmy. The right
    // card must be directly addressable even with a bright sky behind it.
    for (int side : {0, 1}) {
      clear_frame(150, 195, 255);
      add_bottom_bar();
      fill_rect(0.24f, 0.35f, 0.48f, 0.42f, 85, 55, 45);
      fill_rect(0.78f, 0.36f, 0.99f, 0.43f, 85, 55, 45);
      fill_rect(0.228f, 0.46f, 0.46f, 0.68f, 45, 65, 99);
      fill_rect(0.77f, 0.46f, 0.99f, 0.68f, 40, 140, 220);
      const float x = side ? 0.89f : 0.78f;
      fill_rect(x, 0.46f, x + 0.09f, 0.68f, 240, 195, 30);
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 53 + side);
      rex_monitor::SetScreenForTest(SCREEN_MAIN_MENU);
      rex_monitor::GetScreenWatcherState(st, cands);
      TC_ASSERT(st.screen_id == SCREEN_ADVENTURE_CAROUSEL && cands.size() == 8);
      TC_ASSERT(st.hl_col == 2 + side);
    }
    rex_monitor::ClearTestState();
    // Completed boards have a dark objective seal instead of a green A.
    clear_frame(150, 195, 255);
    add_bottom_bar();
    fill_rect(0.45f, 0.025f, 0.74f, 0.115f, 245, 180, 40);
    fill_rect(0.46f, 0.12f, 0.72f, 0.14f, 55, 50, 65);
    fill_rect(0.45f, 0.43f, 0.74f, 0.74f, 101, 139, 144);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 48);
    rex_monitor::SetScreenForTest(SCREEN_MAIN_MENU);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_LEVEL_SELECT && cands.size() == 13);
    rex_monitor::ClearTestState();
    // Tally art can mimic both Adventure's sign and footer for many frames.
    clear_frame(110, 160, 130);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 49);
    rex_monitor::SetScreenForTest(SCREEN_GAMEPLAY);
    add_bottom_bar();
    fill_rect(0.02f, 0.02f, 0.18f, 0.10f, 175, 100, 45);
    for (int seq = 50; seq <= 54; ++seq) {
      rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, seq);
      rex_monitor::GetScreenWatcherState(st, cands);
      TC_ASSERT(st.screen_id == SCREEN_GAMEPLAY && cands.empty());
    }
    clear_frame(60, 90, 110);
    fill_rect(0.35f, 0.87f, 0.52f, 0.95f, 40, 140, 220);
    fill_rect(0.635f, 0.87f, 0.805f, 0.95f, 40, 140, 220);
    fill_rect(0.36f, 0.88f, 0.39f, 0.93f, 200, 40, 40);
    fill_rect(0.76f, 0.88f, 0.79f, 0.93f, 40, 195, 70);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 55);
    rex_monitor::GetScreenWatcherState(st, cands);
    rex_monitor::InjectSyntheticFrameForTest(frame.data(), W, H, 56);
    rex_monitor::GetScreenWatcherState(st, cands);
    TC_ASSERT(st.screen_id == SCREEN_RESULTS && cands.size() == 2);
    rex_monitor::ClearTestState();
  }

  // ---------------------------------------------------------------------------
  // 9) iOS APFS Case-Insensitive VFS & Boot Telemetry Self-Check
  // ---------------------------------------------------------------------------
  {
    rex::ClearCaseInsensitivePathMap();
    rex::RegisterCaseInsensitivePath("Default.xex", "/var/containers/Bundle/peggle2.app/assets/Default.xex");
    rex::RegisterCaseInsensitivePath("assets/pak_stream/mus_peggle2.xsb",
                                     "/var/containers/Bundle/peggle2.app/assets/pak_stream/mus_peggle2.xsb");
    TC_ASSERT(rex::LookupCaseInsensitivePath("game:\\default.xex") ==
              "/var/containers/Bundle/peggle2.app/assets/Default.xex");
    TC_ASSERT(rex::LookupCaseInsensitivePath("d:\\Pak_Stream\\MUS_Peggle2.xsb") ==
              "/var/containers/Bundle/peggle2.app/assets/pak_stream/mus_peggle2.xsb");
    TC_ASSERT(rex::CleanGuestRelativePath("\\??\\save:\\Profile\\User0.dat") == "profile/user0.dat");
    TC_ASSERT(rex::CleanGuestRelativePath("cache:\\shader_01.bin") == "shader_01.bin");
    rex::ClearCaseInsensitivePathMap();
    if (tc_log) AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log", "[TC] Section 9 (VFS case map & path cleaning) passed\n");
  }

#undef TC_ASSERT

  if (tc_log) {
    AppendTcFileLog(
        "C:/Peggle2Recomp/tc_audit.log",
        "[TC] [COLLIDER_TEST] All engine-monitored 2D quad, highlight servo, and gameplay zone checks passed.\n");
  }
  printf("[COLLIDER_TEST] All engine-monitored 2D quad, highlight servo, and gameplay zone checks passed.\n");
  fflush(stdout);
}

static std::filesystem::path GetExeDirectory() {
#ifdef _WIN32
  char exe_buf[MAX_PATH];
  if (GetModuleFileNameA(NULL, exe_buf, MAX_PATH) > 0) {
    return std::filesystem::path(exe_buf).parent_path();
  }
#elif REX_PLATFORM_IOS
  std::string res = rex_ios_get_bundle_resource_dir();
  if (!res.empty()) {
    return std::filesystem::path(res);
  }
#endif
  return std::filesystem::current_path();
}

// ---------------------------------------------------------------------------
// Deterministic Input Record / Replay (tick = player 0 poll count)
// ---------------------------------------------------------------------------
struct InputSample {
  uint64_t tick = 0;
  uint16_t buttons = 0;
  uint8_t lt = 0;
  uint8_t rt = 0;
  int16_t lx = 0;
  int16_t ly = 0;
  int16_t rx = 0;
  int16_t ry = 0;
  uint8_t direct_active = 0;
  float direct_angle = 0.0f;
};

static bool InputStateEquals(const InputSample& a, const InputSample& b) {
  if (a.buttons != b.buttons || a.lt != b.lt || a.rt != b.rt ||
      a.lx != b.lx || a.ly != b.ly || a.rx != b.rx || a.ry != b.ry ||
      a.direct_active != b.direct_active) {
    return false;
  }
  if (a.direct_active != 0 && std::abs(a.direct_angle - b.direct_angle) > 1e-6f) {
    return false;
  }
  return true;
}

static std::mutex g_input_rec_mutex;
static std::atomic<bool> g_rec_active{false};
static std::atomic<uint64_t> g_rec_tick{0};
static std::atomic<bool> g_play_active{false};
static std::atomic<uint64_t> g_play_tick{0};
static std::atomic<uint64_t> g_play_end_tick{0};

static std::ofstream g_rec_stream;
static std::filesystem::path g_rec_path;
static bool g_rec_has_prev = false;
static InputSample g_rec_prev{};
static bool g_rec_dirty = false;

struct ReplayMenuEvent {
  uint64_t tick = 0;
  float nx = -1.0f;
  float ny = -1.0f;
  uint8_t click = 0;
  uint8_t hover = 0;
};

struct ReplaySnapEvent {
  uint64_t tick = 0;
  std::string path;
};

struct ReplayEdramEvent {
  uint64_t tick = 0;
  int mode = 0;
};

static std::vector<InputSample> g_play_events;
static size_t g_play_cursor = 0;
static InputSample g_play_current{};
static std::filesystem::path g_play_path;
static std::vector<ReplayMenuEvent> g_play_menu_events;
static size_t g_play_menu_cursor = 0;
static bool g_play_menu_active = false;
static float g_play_menu_x = 0.5f;
static float g_play_menu_y = 0.5f;
static bool g_play_menu_hover = false;
static bool g_play_menu_click_queued = false;
static std::vector<ReplaySnapEvent> g_play_snap_events;
static size_t g_play_snap_cursor = 0;
static std::vector<ReplayEdramEvent> g_play_edram_events;
static size_t g_play_edram_cursor = 0;
static uint64_t g_play_exit_tick = 0;
static uint16_t g_play_prev_action_mask = 0;
static uint16_t g_play_dpad_mask = 0;
static int g_play_dpad_ticks = 0;
static uint16_t g_play_btn_mask = 0;
static int g_play_btn_ticks = 0;

static std::atomic<bool> g_test_replay_mode{false};
static std::atomic<bool> g_test_replay_started{false};
static std::atomic<uint64_t> g_test_replay_boot_ms{0};

static bool HasCmdFlag(const char* flag) {
#ifdef _WIN32
  const char* cmd = GetCommandLineA();
  return cmd && flag && std::strstr(cmd, flag) != nullptr;
#else
  (void)flag;
  return false;
#endif
}

static bool IsTestReplayMode() {
  return HasCmdFlag("--test-replay") || IsEnvFlagEnabled("PEGGLE_AUTO_REPLAY");
}

static void TriggerTestReplayExit(const char* reason, int code = 0) {
  printf("[TEST-REPLAY] Exiting (%s)\n", reason ? reason : "done");
  fflush(stdout);
  rex_monitor::FlushReplayHitboxAudit();
  rex_monitor::FlushLog();
  ForceTerminateProcess(code);
}

static std::filesystem::path ResolveDefaultRecordPath() {
  std::string cvar_rec = REXCVAR_GET(record_input);
  if (!cvar_rec.empty()) return std::filesystem::path(cvar_rec);
  std::error_code ec;
  if (std::filesystem::is_directory("C:/Peggle2Recomp/captures", ec)) {
    return std::filesystem::path("C:/Peggle2Recomp/captures/last_recording.rec");
  }
  return GetExeDirectory() / "last_recording.rec";
}

static std::filesystem::path ResolveDefaultReplayPath() {
  std::string cvar_play = REXCVAR_GET(replay_input);
  if (!cvar_play.empty()) return std::filesystem::path(cvar_play);
  std::filesystem::path def = ResolveDefaultRecordPath();
  std::error_code ec;
  if (std::filesystem::exists(def, ec)) return def;
  const char* fallbacks[] = {
      "C:/Peggle2Recomp/captures/test_replay_audit.rec",
      "C:/Peggle2Recomp/captures/m3_drive.rec",
  };
  for (const char* fb : fallbacks) {
    std::filesystem::path p(fb);
    if (std::filesystem::exists(p, ec)) return p;
  }
  return def;
}

static void StopInputRecordingLocked() {
  if (!g_rec_active.load(std::memory_order_relaxed)) return;
  uint64_t total_ticks = g_rec_tick.load(std::memory_order_relaxed);
  if (g_rec_stream.is_open()) {
    g_rec_stream << "# end_tick " << total_ticks << "\n";
    g_rec_stream.flush();
    g_rec_stream.close();
  }
  g_rec_active.store(false, std::memory_order_relaxed);
  g_rec_has_prev = false;
  g_rec_dirty = false;
  printf("[INPUT] Recording saved (%llu ticks) -> %s\n",
         static_cast<unsigned long long>(total_ticks), g_rec_path.string().c_str());
  fflush(stdout);
}

static void StopInputReplayLocked(const char* reason) {
  if (!g_play_active.load(std::memory_order_relaxed)) return;
  uint64_t cur_tick = g_play_tick.load(std::memory_order_relaxed);
  g_play_active.store(false, std::memory_order_relaxed);
  g_mouse_direct_active.store(false, std::memory_order_relaxed);
  g_play_events.clear();
  g_play_cursor = 0;
  g_play_current = InputSample{};
  g_play_menu_events.clear();
  g_play_menu_cursor = 0;
  g_play_menu_active = false;
  g_play_menu_hover = false;
  g_play_menu_click_queued = false;
  g_play_snap_events.clear();
  g_play_snap_cursor = 0;
  g_play_exit_tick = 0;
  g_play_prev_action_mask = 0;
  g_play_dpad_mask = 0;
  g_play_dpad_ticks = 0;
  g_play_btn_mask = 0;
  g_play_btn_ticks = 0;
  printf("[INPUT] Replay %s at tick %llu (%s)\n", reason,
         static_cast<unsigned long long>(cur_tick), g_play_path.string().c_str());
  fflush(stdout);
}

static bool StartInputRecording(const std::filesystem::path& path) {
  std::lock_guard<std::mutex> lock(g_input_rec_mutex);
  StopInputReplayLocked("stopped for recording");
  StopInputRecordingLocked();

  std::error_code ec;
  if (path.has_parent_path()) {
    std::filesystem::create_directories(path.parent_path(), ec);
  }
  g_rec_stream.open(path, std::ios::out | std::ios::trunc);
  if (!g_rec_stream.is_open()) {
    printf("[INPUT] ERROR: Failed to open recording file: %s\n", path.string().c_str());
    fflush(stdout);
    return false;
  }
  g_rec_path = path;
  g_rec_stream << "# peggle2 input recording v1\n"
               << "# tick buttons lt rt lx ly rx ry direct_active direct_angle\n";
  g_rec_stream.flush();
  g_rec_tick.store(0, std::memory_order_relaxed);
  g_rec_has_prev = false;
  g_rec_prev = InputSample{};
  g_rec_dirty = false;
  g_rec_active.store(true, std::memory_order_relaxed);
  printf("[INPUT] Recording started -> %s\n", g_rec_path.string().c_str());
  fflush(stdout);
  return true;
}

static void StopInputRecording() {
  std::lock_guard<std::mutex> lock(g_input_rec_mutex);
  StopInputRecordingLocked();
}

static bool StartInputReplay(const std::filesystem::path& path) {
  std::lock_guard<std::mutex> lock(g_input_rec_mutex);
  StopInputRecordingLocked();
  StopInputReplayLocked("restarted");

  std::ifstream in(path);
  if (!in.is_open()) {
    printf("[INPUT] ERROR: Failed to open replay file: %s\n", path.string().c_str());
    fflush(stdout);
    return false;
  }

  std::vector<InputSample> parsed;
  std::vector<ReplayMenuEvent> parsed_menu;
  std::vector<ReplaySnapEvent> parsed_snap;
  std::vector<ReplayEdramEvent> parsed_edram;
  uint64_t parsed_exit_tick = 0;
  bool has_end_tick = false;
  uint64_t parsed_end_tick = 0;
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream iss(line);
    std::string first;
    if (!(iss >> first)) continue;
    if (first[0] == '#') {
      if (first == "#") {
        std::string tag;
        if (!(iss >> tag)) continue;
        if (tag == "end_tick") {
          uint64_t val = 0;
          if (iss >> val) {
            has_end_tick = true;
            parsed_end_tick = val;
          }
        } else if (tag == "menu") {
          ReplayMenuEvent me{};
          int clk = 0, hov = 0;
          if (iss >> me.tick >> me.nx >> me.ny >> clk >> hov) {
            me.click = clk ? 1 : 0;
            me.hover = hov ? 1 : 0;
            parsed_menu.push_back(me);
            parsed_end_tick = (std::max)(parsed_end_tick, me.tick + 1);
            has_end_tick = true;
          }
        } else if (tag == "snap") {
          ReplaySnapEvent se{};
          if (iss >> se.tick >> se.path) {
            parsed_snap.push_back(std::move(se));
            parsed_end_tick = (std::max)(parsed_end_tick, parsed_snap.back().tick + 1);
            has_end_tick = true;
          }
        } else if (tag == "edram") {
          ReplayEdramEvent ee{};
          std::string mode_tok;
          if (iss >> ee.tick >> mode_tok) {
            if (mode_tok == "rtv" || mode_tok == "RTV") ee.mode = kEdramRtv;
            else if (mode_tok == "rov" || mode_tok == "ROV") ee.mode = kEdramRov;
            else ee.mode = kEdramAuto;
            parsed_edram.push_back(ee);
            parsed_end_tick = (std::max)(parsed_end_tick, ee.tick + 1);
            has_end_tick = true;
          }
        } else if (tag == "exit") {
          uint64_t val = 0;
          if (iss >> val) {
            parsed_exit_tick = val;
            parsed_end_tick = (std::max)(parsed_end_tick, val + 1);
            has_end_tick = true;
          }
        }
      }
      continue;
    }

    InputSample s{};
    try {
      s.tick = std::stoull(first, nullptr, 0);
      std::string btn_tok;
      int lt_i = 0, rt_i = 0, lx_i = 0, ly_i = 0, rx_i = 0, ry_i = 0;
      if (!(iss >> btn_tok >> lt_i >> rt_i >> lx_i >> ly_i >> rx_i >> ry_i)) continue;
      s.buttons = static_cast<uint16_t>(std::stoul(btn_tok, nullptr, 0));
      s.lt = static_cast<uint8_t>(std::clamp(lt_i, 0, 255));
      s.rt = static_cast<uint8_t>(std::clamp(rt_i, 0, 255));
      s.lx = static_cast<int16_t>(std::clamp(lx_i, -32768, 32767));
      s.ly = static_cast<int16_t>(std::clamp(ly_i, -32768, 32767));
      s.rx = static_cast<int16_t>(std::clamp(rx_i, -32768, 32767));
      s.ry = static_cast<int16_t>(std::clamp(ry_i, -32768, 32767));
      int da_i = 0;
      float ang_f = 0.0f;
      if (iss >> da_i) {
        s.direct_active = (da_i != 0) ? 1 : 0;
        if (iss >> ang_f) {
          s.direct_angle = std::isfinite(ang_f) ? ang_f : 0.0f;
        }
      }
      parsed.push_back(s);
    } catch (...) {
      continue;
    }
  }

  if (parsed.empty() && parsed_menu.empty() && parsed_snap.empty() && parsed_edram.empty() &&
      (!has_end_tick || parsed_end_tick == 0)) {
    printf("[INPUT] WARNING: Replay file has no events: %s\n", path.string().c_str());
    fflush(stdout);
    return false;
  }

  std::stable_sort(parsed.begin(), parsed.end(),
                   [](const InputSample& a, const InputSample& b) { return a.tick < b.tick; });
  std::stable_sort(parsed_menu.begin(), parsed_menu.end(),
                   [](const ReplayMenuEvent& a, const ReplayMenuEvent& b) { return a.tick < b.tick; });
  std::stable_sort(parsed_snap.begin(), parsed_snap.end(),
                   [](const ReplaySnapEvent& a, const ReplaySnapEvent& b) { return a.tick < b.tick; });
  std::stable_sort(parsed_edram.begin(), parsed_edram.end(),
                   [](const ReplayEdramEvent& a, const ReplayEdramEvent& b) { return a.tick < b.tick; });
  uint64_t end_tick = parsed.empty() ? 0 : (parsed.back().tick + 1);
  if (has_end_tick) {
    end_tick = (std::max)(end_tick, parsed_end_tick);
  }

  g_play_path = path;
  g_play_events = std::move(parsed);
  g_play_menu_events = std::move(parsed_menu);
  g_play_snap_events = std::move(parsed_snap);
  g_play_edram_events = std::move(parsed_edram);
  g_play_exit_tick = parsed_exit_tick;
  g_play_cursor = 0;
  g_play_menu_cursor = 0;
  g_play_snap_cursor = 0;
  g_play_edram_cursor = 0;
  g_play_menu_active = false;
  g_play_menu_hover = false;
  g_play_menu_click_queued = false;
  g_play_prev_action_mask = 0;
  g_play_dpad_mask = 0;
  g_play_dpad_ticks = 0;
  g_play_btn_mask = 0;
  g_play_btn_ticks = 0;
  g_play_current = InputSample{};
  g_play_tick.store(0, std::memory_order_relaxed);
  g_play_end_tick.store(end_tick, std::memory_order_relaxed);
  g_play_active.store(true, std::memory_order_relaxed);
  printf("[INPUT] Replay started (%zu events, %zu menu, %zu snap, %llu ticks) <- %s\n",
         g_play_events.size(), g_play_menu_events.size(), g_play_snap_events.size(),
         static_cast<unsigned long long>(end_tick), g_play_path.string().c_str());
  fflush(stdout);
  return true;
}

static void StopInputReplay() {
  std::lock_guard<std::mutex> lock(g_input_rec_mutex);
  StopInputReplayLocked("stopped");
}

static bool TryStepInputReplay(InputSample& out, uint64_t now_ms) {
  bool menu_active = false;
  float mx = 0.5f, my = 0.5f;
  bool mhover = false, mclick = false;
  std::vector<std::string> due_snaps;
  int pending_edram_mode = -1;
  bool do_exit = false;
  uint64_t cur_tick = 0;
  bool replay_finished = false;
  {
    std::lock_guard<std::mutex> lock(g_input_rec_mutex);
    if (!g_play_active.load(std::memory_order_relaxed)) return false;

    uint64_t tick = g_play_tick.load(std::memory_order_relaxed);
    uint64_t end_tick = g_play_end_tick.load(std::memory_order_relaxed);
    cur_tick = tick;
    if (tick >= end_tick) {
      StopInputReplayLocked("finished");
      out = InputSample{};
      replay_finished = true;
    } else {
      while (g_play_cursor < g_play_events.size() && g_play_events[g_play_cursor].tick <= tick) {
        g_play_current = g_play_events[g_play_cursor++];
      }
      while (g_play_menu_cursor < g_play_menu_events.size() &&
             g_play_menu_events[g_play_menu_cursor].tick <= tick) {
        const auto& me = g_play_menu_events[g_play_menu_cursor++];
        if (me.nx < 0.0f || me.ny < 0.0f) {
          g_play_menu_active = false;
        } else {
          g_play_menu_active = true;
          g_play_menu_x = me.nx;
          g_play_menu_y = me.ny;
          g_play_menu_hover = (me.hover != 0);
          if (me.click) g_play_menu_click_queued = true;
        }
      }
      while (g_play_snap_cursor < g_play_snap_events.size() &&
             g_play_snap_events[g_play_snap_cursor].tick <= tick) {
        due_snaps.push_back(g_play_snap_events[g_play_snap_cursor++].path);
      }
      while (g_play_edram_cursor < g_play_edram_events.size() &&
             g_play_edram_events[g_play_edram_cursor].tick <= tick) {
        pending_edram_mode = g_play_edram_events[g_play_edram_cursor++].mode;
      }
      if (g_play_exit_tick > 0 && tick >= g_play_exit_tick) {
        do_exit = true;
      }

      out = g_play_current;
      menu_active = g_play_menu_active;
      mx = g_play_menu_x;
      my = g_play_menu_y;
      mhover = g_play_menu_hover;
      mclick = g_play_menu_click_queued;
      g_play_menu_click_queued = false;
      g_play_tick.store(tick + 1, std::memory_order_relaxed);
    }
  }
  if (replay_finished) {
    if (g_test_replay_mode.load(std::memory_order_relaxed)) {
      TriggerTestReplayExit("replay finished", 0);
    }
    return true;  // Emit one neutral frame so no buttons remain latched on exit.
  }

#if !REX_PLATFORM_IOS
  if (pending_edram_mode >= 0) {
    g_opt_edram_mode.store(pending_edram_mode, std::memory_order_relaxed);
    ApplyEdramModeSetting(pending_edram_mode, true);
    SaveUserSettings();
    printf("[INPUT] Replay # edram mode=%d at tick %llu\n", pending_edram_mode,
           static_cast<unsigned long long>(cur_tick));
    fflush(stdout);
  }
#endif

  for (const auto& spath : due_snaps) {
#if !REX_PLATFORM_IOS
    peggle2::native_renderer::TriggerNativeDiagOneShot();
#endif
    RexScreenWatcherStatus st{};
    size_t cnt = 0;
    const bool ok = rex_monitor::SaveScreenWatcherPng(spath.c_str(), &st, &cnt);
    printf("[SNAP] tick=%llu ok=%d screen=%s cand=%zu hl=%s(%d,%d) tgt=%s motion=%.1f%% hash=0x%08X -> %s\n",
           static_cast<unsigned long long>(cur_tick), ok ? 1 : 0,
           st.screen_name[0] ? st.screen_name : "UNKNOWN", cnt,
           st.has_highlight ? st.hl_name : "none", int(st.hl_row), int(st.hl_col),
           st.has_target ? st.target_name : "None", st.motion_pct, st.pixel_hash, spath.c_str());
    fflush(stdout);
  }

  if (menu_active && !(rex_monitor::IsInGameplay() &&
                       rex_monitor::GetCurrentScreenId() == SCREEN_GAMEPLAY)) {
    g_hud_cursor_nx.store(mx, std::memory_order_relaxed);
    g_hud_cursor_ny.store(my, std::memory_order_relaxed);
    g_hud_cursor_valid.store(true, std::memory_order_relaxed);
    RexMonitorServoOutput srv =
        rex_monitor::StepMenuFocusServo(mx, my, mhover, mclick, false, now_ms);
    g_telemetry_hover_id.store(srv.has_target ? (srv.aligned ? "AlignedBtn" : "MenuBtn") : "None",
                               std::memory_order_relaxed);
    if (srv.suppress_navigation) g_play_dpad_ticks = 0;
    if (srv.buttons_or_mask & 0x000F) {
      g_play_dpad_mask = srv.buttons_or_mask & 0x000F;
      g_play_dpad_ticks = 4;
    }
    if (srv.buttons_or_mask & (0x1000 | 0x2000 | 0x8000 | 0x0200)) {
      g_play_dpad_ticks = 0;
      g_play_btn_mask = srv.buttons_or_mask & (0x1000 | 0x2000 | 0x8000 | 0x0200);
      g_play_btn_ticks = 3;
    }
  } else {
    g_hud_cursor_valid.store(false, std::memory_order_relaxed);
    const uint16_t act = out.buttons & 0xB010;
    const uint16_t edge = act & static_cast<uint16_t>(~g_play_prev_action_mask);
    g_play_prev_action_mask = act;
    if (edge != 0) {
      rex_monitor::NotifyMenuActionInput(edge, now_ms);
    }
  }

  if (g_play_dpad_ticks > 0) {
    --g_play_dpad_ticks;
    out.buttons |= g_play_dpad_mask;
  }
  if (g_play_btn_ticks > 0) {
    --g_play_btn_ticks;
    out.buttons |= g_play_btn_mask;
  }

  if (do_exit) {
    printf("[INPUT] Replay # exit cleanly at tick %llu\n",
           static_cast<unsigned long long>(cur_tick));
    fflush(stdout);
    rex_monitor::FlushReplayHitboxAudit();
    rex_monitor::FlushLog();
    ForceTerminateProcess(0);
  }
  return true;
}

static void RecordInputSample(const InputSample& s) {
  std::lock_guard<std::mutex> lock(g_input_rec_mutex);
  if (!g_rec_active.load(std::memory_order_relaxed) || !g_rec_stream.is_open()) return;

  uint64_t tick = g_rec_tick.fetch_add(1, std::memory_order_relaxed);
  if (!g_rec_has_prev || !InputStateEquals(g_rec_prev, s)) {
    char line[160];
    std::snprintf(line, sizeof(line), "%llu 0x%04X %u %u %d %d %d %d %u %.6f\n",
                  static_cast<unsigned long long>(tick),
                  static_cast<unsigned int>(s.buttons),
                  static_cast<unsigned int>(s.lt),
                  static_cast<unsigned int>(s.rt),
                  static_cast<int>(s.lx),
                  static_cast<int>(s.ly),
                  static_cast<int>(s.rx),
                  static_cast<int>(s.ry),
                  static_cast<unsigned int>(s.direct_active),
                  s.direct_active ? s.direct_angle : 0.0f);
    g_rec_stream << line;
    g_rec_prev = s;
    g_rec_has_prev = true;
    g_rec_dirty = true;
  }
  if (g_rec_dirty && (tick % 60 == 0)) {
    g_rec_stream.flush();
    g_rec_dirty = false;
  }
}

// Global guest simulation step dt (seconds), statically initialized to 1/60s at compile time
extern "C" double g_active_guest_dt = 1.0 / 60.0;
extern "C" double g_guest_step_dt = 1.0 / 60.0;

// Deterministic clean dt helper for HUD telemetry and guest frame-wait pacing
extern "C" float GetDeterministicPresetDtMs() {
  return static_cast<float>(g_active_guest_dt * 1000.0);
}

extern "C" float GetDeterministicPresetDtSec() {
  return static_cast<float>(g_active_guest_dt);
}

#if !REX_PLATFORM_IOS
extern "C" unsigned TakeNativeUiDrawCount();
#endif
extern "C" uint32_t GetActiveTargetFps() {
  int fps_idx = g_target_fps_index.load(std::memory_order_relaxed);
  if (fps_idx < 0 || fps_idx >= kFpsCount) fps_idx = kDefaultTargetFpsIdx;
  const uint32_t hz = kFpsPresets[fps_idx].hz;
#if REX_PLATFORM_IOS
  if (hz == 30 || (g_opt_low_power_scale.load() && rex_ios_power_tag()[0])) return 30;
  return hz == 40 || g_power_mode.load() ? 40 : 60;
#else
  if (g_power_mode.load(std::memory_order_relaxed)) return 40;
  // Select the SDK's guest-frame gate for high refresh displays. Explicit
  // uncapped presentation remains available for profiling.
  if (hz > 60 && g_opt_limiter.load(std::memory_order_relaxed) != kLimiterUncapped) return 60;
#endif
  return hz;
}

// ---------------------------------------------------------------------------
// D3D Presentation Interval Hook (0x826199B0)
// ---------------------------------------------------------------------------
static std::atomic<bool> g_run_second_sim_step{false};

extern "C" REX_FUNC(sub_826199B0) {
  REX_FUNC_PROLOGUE();
  int vsync = g_opt_vsync.load(std::memory_order_relaxed);
  // Interval 0 = IMMEDIATE (Host Pacer controls cadence without DXGI 60Hz clamp)
  // Interval 1 = ONE (Swapchain VSync)
  uint32_t interval = (vsync == kVSyncOn) ? 1 : 0;
  REX_STORE_U32(ctx.r3.u32 + 14000, interval);
}

// ---------------------------------------------------------------------------
// Host keyboard state for the F-key hotkeys and F1 menu navigation.
// Windows polls GetAsyncKeyState. Other desktop platforms have no equivalent, so
// track key state from the SDK window's input events (whose VirtualKey codes are
// the Win32 VK_ values) and answer with the same bits.
// ---------------------------------------------------------------------------
#if !defined(_WIN32) && !REX_PLATFORM_IOS
#define PEGGLE_HOST_KEY_TRACKER 1
#ifndef VK_RETURN
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F9 0x78
#endif
#ifndef VK_LBUTTON
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_SHIFT 0x10
#define VK_SPACE 0x20
#define VK_LSHIFT 0xA0
#endif

// Mouse buttons are tracked under their VK_ codes too, so one table answers
// both keyboard and mouse queries. The cursor position is kept in window
// client coordinates (physical pixels), which is what the Windows path gets
// from GetCursorPos + ScreenToClient.
class HostKeyTracker final : public rex::ui::WindowInputListener,
                             public rex::ui::WindowListener {
 public:
  void Attach(rex::ui::Window* window) {
    if (!window) return;
    focused_.store(window->HasFocus(), std::memory_order_relaxed);
    StoreSize(window);
    // Highest z-order so the tracker sees input before ImGui or other listeners
    // can mark it handled; it never marks anything handled itself.
    window->AddInputListener(this, SIZE_MAX);
    window->AddListener(this);
  }
  void OnKeyDown(rex::ui::KeyEvent& e) override {
    SetVk(static_cast<int>(e.virtual_key()), true);
  }
  void OnKeyUp(rex::ui::KeyEvent& e) override {
    SetVk(static_cast<int>(e.virtual_key()), false);
  }
  void OnMouseDown(rex::ui::MouseEvent& e) override {
    SetPos(e);
    SetVk(ButtonVk(e.button()), true);
  }
  void OnMouseUp(rex::ui::MouseEvent& e) override {
    SetPos(e);
    SetVk(ButtonVk(e.button()), false);
  }
  void OnMouseMove(rex::ui::MouseEvent& e) override { SetPos(e); }
  void OnMouseWheel(rex::ui::MouseEvent& e) override {
    // Same sign and scale as WM_MOUSEWHEEL: +120 per detent away from the user.
    wheel_.fetch_add(e.scroll_y(), std::memory_order_relaxed);
  }
  void OnGotFocus(rex::ui::UISetupEvent&) override {
    focused_.store(true, std::memory_order_relaxed);
  }
  void OnLostFocus(rex::ui::UISetupEvent&) override {
    focused_.store(false, std::memory_order_relaxed);
    for (auto& k : down_) k.store(false, std::memory_order_relaxed);
  }
  void OnResize(rex::ui::UISetupEvent& e) override { StoreSize(e.target()); }

  // GetAsyncKeyState bits: 0x8000 = down now, 0x0001 = pressed since the last call.
  // Consumes the pressed bit; use Down() where only the held state matters, so
  // the F-key handler still sees its edges.
  uint16_t Poll(int vk) {
    if (vk <= 0 || vk >= 256) return 0;
    uint16_t state = down_[vk].load(std::memory_order_relaxed) ? 0x8000 : 0;
    if (pressed_[vk].exchange(false, std::memory_order_relaxed)) state |= 0x0001;
    return state;
  }
  bool Down(int vk) const {
    if (vk <= 0 || vk >= 256) return false;
    return down_[vk].load(std::memory_order_relaxed);
  }
  bool focused() const { return focused_.load(std::memory_order_relaxed); }
  int TakeWheel() { return wheel_.exchange(0, std::memory_order_relaxed); }

  // Cursor position in client pixels, and the client size. False until the
  // pointer has entered the window at least once.
  bool GetCursor(int* x, int* y, int* client_w, int* client_h) const {
    if (!has_pos_.load(std::memory_order_acquire)) return false;
    const uint64_t packed = pos_.load(std::memory_order_relaxed);
    *x = static_cast<int32_t>(static_cast<uint32_t>(packed >> 32));
    *y = static_cast<int32_t>(static_cast<uint32_t>(packed));
    const uint64_t size = size_.load(std::memory_order_relaxed);
    *client_w = static_cast<int>(size >> 32);
    *client_h = static_cast<int>(size & 0xFFFFFFFFu);
    return true;
  }

 private:
  static int ButtonVk(rex::ui::MouseEvent::Button button) {
    using Button = rex::ui::MouseEvent::Button;
    switch (button) {
      case Button::kLeft:
        return VK_LBUTTON;
      case Button::kRight:
        return VK_RBUTTON;
      case Button::kMiddle:
        return VK_MBUTTON;
      case Button::kX1:
        return VK_XBUTTON1;
      case Button::kX2:
        return VK_XBUTTON2;
      default:
        return 0;
    }
  }
  void StoreSize(rex::ui::Window* window) {
    if (!window) return;
    size_.store((uint64_t(window->GetActualPhysicalWidth()) << 32) |
                    window->GetActualPhysicalHeight(),
                std::memory_order_relaxed);
  }
  void SetPos(const rex::ui::MouseEvent& e) {
    // Packed so a reader never sees x from one event and y from another.
    pos_.store((uint64_t(uint32_t(e.x())) << 32) | uint32_t(e.y()), std::memory_order_relaxed);
    has_pos_.store(true, std::memory_order_release);
  }
  void SetVk(int vk, bool down) {
    if (vk <= 0 || vk >= 256) return;
    if (down && !down_[vk].load(std::memory_order_relaxed)) {
      pressed_[vk].store(true, std::memory_order_relaxed);
    }
    down_[vk].store(down, std::memory_order_relaxed);
  }
  std::atomic<bool> down_[256] = {};
  std::atomic<bool> pressed_[256] = {};
  std::atomic<bool> focused_{false};
  std::atomic<uint64_t> pos_{0};
  std::atomic<uint64_t> size_{0};
  std::atomic<bool> has_pos_{false};
  std::atomic<int> wheel_{0};
};
static HostKeyTracker g_host_keys;
#endif

static inline uint16_t PeggleKeyState(int vk) {
#ifdef _WIN32
  return static_cast<uint16_t>(GetAsyncKeyState(vk));
#elif defined(PEGGLE_HOST_KEY_TRACKER)
  return g_host_keys.Poll(vk);
#else
  (void)vk;
  return 0;
#endif
}

// Held state only. Unlike PeggleKeyState it leaves the pressed-since-last-poll
// bit alone, so gameplay polling does not eat the F-key handler's edges.
static inline bool PeggleKeyDown(int vk) {
#ifdef _WIN32
  return (GetAsyncKeyState(vk) & 0x8000) != 0;
#elif defined(PEGGLE_HOST_KEY_TRACKER)
  return g_host_keys.Down(vk);
#else
  (void)vk;
  return false;
#endif
}

// ---------------------------------------------------------------------------
// Presentation Swap Wrapper (0x8261FE50) calling VdSwap
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_8261FE50);
extern "C" REX_FUNC(sub_8261FE50) {
  REX_FUNC_PROLOGUE();
  ScopedMainThreadStage stage_guard("sub_8261FE50");
  g_hook_total_calls.fetch_add(1, std::memory_order_relaxed);

#if defined(_WIN32) || defined(PEGGLE_HOST_KEY_TRACKER)
  // Edge-detected keyboard polling for F1 and menu navigation
  auto poll_key_edge = [](int vk, bool& prev_state) -> bool {
    const uint16_t state = PeggleKeyState(vk);
    bool down = (state & 0x8000) != 0;
    bool pressed = ((state & 0x0001) != 0) || (down && !prev_state);
    prev_state = down;
    return pressed;
  };

  static bool prev_f1 = false;
  static bool prev_f2 = false;
  static bool prev_f3 = false;
  static bool prev_f5 = false;
  static bool prev_f6 = false;
  static bool prev_f7 = false;
  static bool prev_f9 = false;
  static bool prev_up = false;
  static bool prev_down = false;
  static bool prev_left = false;
  static bool prev_right = false;
  static bool prev_enter = false;
  static bool prev_esc = false;

#ifdef _WIN32
  HWND fg_swap = GetForegroundWindow();
  DWORD fg_pid = 0;
  if (fg_swap) GetWindowThreadProcessId(fg_swap, &fg_pid);
  bool swap_game_active = (fg_pid == GetCurrentProcessId());
#else
  bool swap_game_active = g_host_keys.focused();
#endif

  if (poll_key_edge(VK_F1, prev_f1) && swap_game_active) {
    bool cur = g_menu_open.load(std::memory_order_relaxed);
    bool next = !cur;
    g_menu_open.store(next, std::memory_order_relaxed);
    if (!next) {
      g_cheats_submenu_open.store(false, std::memory_order_relaxed);
    }
  }

  if (poll_key_edge(VK_F2, prev_f2) && swap_game_active) {
    int cur = g_opt_mouse_aim.load(std::memory_order_relaxed);
    g_opt_mouse_aim.store((cur + 1) % kAimModeCount, std::memory_order_relaxed);
    SaveUserSettings();
  }
  if (poll_key_edge(VK_F3, prev_f3) && swap_game_active) {
    int cur = g_opt_menu_mode.load(std::memory_order_relaxed);
    g_opt_menu_mode.store((cur + 1) % kMenuModeCount, std::memory_order_relaxed);
    SaveUserSettings();
  }
#if !REX_PLATFORM_IOS
  if (poll_key_edge(VK_F5, prev_f5) && swap_game_active) {
    int cur = g_opt_renderer.load(std::memory_order_relaxed);
    int next = (cur + 1) % peggle2::native_renderer::kRendererCount;
    g_opt_renderer.store(next, std::memory_order_relaxed);
    ApplyRendererSetting(next, true);
    SaveUserSettings();
  }
#endif

  if (poll_key_edge(VK_F6, prev_f6) && swap_game_active) {
    if (g_rec_active.load(std::memory_order_relaxed)) {
      StopInputRecording();
    } else {
      StartInputRecording(ResolveDefaultRecordPath());
    }
  }
  if (poll_key_edge(VK_F7, prev_f7) && swap_game_active) {
    if (g_play_active.load(std::memory_order_relaxed)) {
      StopInputReplay();
    } else {
      StartInputReplay(ResolveDefaultReplayPath());
    }
  }
  if (poll_key_edge(VK_F9, prev_f9) && swap_game_active) {
    g_manual_diag_requested.store(true, std::memory_order_release);
  }

  const bool esc_edge = poll_key_edge(VK_ESCAPE, prev_esc);
  const bool up_edge = poll_key_edge(VK_UP, prev_up);
  const bool down_edge = poll_key_edge(VK_DOWN, prev_down);
  const bool left_edge = poll_key_edge(VK_LEFT, prev_left);
  const bool right_edge = poll_key_edge(VK_RIGHT, prev_right) || poll_key_edge(VK_RETURN, prev_enter);

  if (g_menu_open.load(std::memory_order_relaxed) && swap_game_active) {
    if (esc_edge) {
      HandleMenuBack();
    }
    if (up_edge) {
      StepActiveMenuSelection(-1);
    }
    if (down_edge) {
      StepActiveMenuSelection(1);
    }

    if (left_edge || right_edge) {
      StepActiveMenuItem(right_edge ? 1 : -1);
    }
  }
#endif

  // Synchronize presentation interval and SDK vsync/refresh settings
  int vsync = g_opt_vsync.load(std::memory_order_relaxed);
  int fps_idx = g_target_fps_index.load(std::memory_order_relaxed);
  if (fps_idx < 0 || fps_idx >= kFpsCount) fps_idx = kDefaultTargetFpsIdx;
  int limiter_idx = g_opt_limiter.load(std::memory_order_relaxed);
#if REX_PLATFORM_IOS
  // CADisplayLink owns presentation. The SDK duplicate-frame gate can otherwise
  // discard a fresh Metal texture and wait 33.333 ms for its next paint.
  rex::ui::Presenter::SetUncappedPresent(true);
#else
  const bool is_uncapped = !g_power_mode.load(std::memory_order_relaxed) &&
      (fps_idx == kFpsUncapped || limiter_idx == kLimiterUncapped);
  rex::ui::Presenter::SetUncappedPresent(is_uncapped);
#endif

  const uint32_t target_hz = GetActiveTargetFps();
  uint32_t interval = (vsync == kVSyncOn) ? 1 : 0;
  REX_STORE_U32(ctx.r3.u32 + 14000, interval);

  // Guest simulation logic dt is strictly locked to 1/60s (0.016666668f)
  g_active_guest_dt = 1.0 / 60.0;
  g_guest_step_dt = 1.0 / 60.0;

  static int last_synced_vsync = -1;
  static uint32_t last_synced_hz = ~0u;
  static int last_synced_limiter = -1;
  static int last_synced_res = -1;
  static int last_synced_tex = -1;
  static int last_synced_audio = -1;

  if (last_synced_vsync != vsync || last_synced_hz != target_hz || last_synced_limiter != limiter_idx) {
    rex::cvar::SetFlagByName("vsync", (vsync == kVSyncOn) ? "true" : "false");
    rex::cvar::SetFlagByName("VSyncInterval", (vsync == kVSyncOn) ? "1" : "0");
    rex::cvar::SetFlagByName("TargetFPS", std::to_string(target_hz));
    rex::cvar::SetFlagByName("target_fps", std::to_string(target_hz));
    rex::cvar::SetFlagByName("display_refresh_rate", std::to_string(target_hz));
    // Keep Xbox 360 guest display/VBlank cadence locked to 60 Hz across all host refresh presets.
    rex::cvar::SetFlagByName("video_mode_refresh_rate", "60");
#if REX_PLATFORM_IOS
    rex_ios_set_target_fps(target_hz);
#endif
    last_synced_vsync = vsync;
    last_synced_hz = target_hz;
    last_synced_limiter = limiter_idx;
  }

  int res_idx = g_opt_res.load(std::memory_order_relaxed);
#if REX_PLATFORM_IOS
  const bool cooler = g_power_mode.load() || (g_opt_low_power_scale.load() && rex_ios_power_tag()[0]);
  static int was_cooler = -1;
  if (int(cooler) != was_cooler) {
    peggle2::hd::GetHdTexturePack().PausePrewarm(cooler);
    was_cooler = cooler;
  }
  rex_ios_set_low_power_auto_scale_enabled(g_opt_low_power_scale.load() != 0);
  const bool lp_075 = rex_ios_is_low_power_075x_active();
  if (cooler) {
    res_idx = std::min(res_idx, int(lp_075 ? kRes540p : kRes720p));
  }
  // Space target reallocations across guest ticks. Keep the saved preference intact.
  static unsigned settle_ticks = 0;
  if (last_synced_res > res_idx && cooler) {
    res_idx = settle_ticks ? last_synced_res : last_synced_res - 1;
    settle_ticks = settle_ticks ? settle_ticks - 1 : 29;
  } else {
    settle_ticks = 0;
  }
  g_ios_effective_res.store(res_idx);
#else
  if (g_desktop_window) {
    peggle2::native_renderer::SetWindowPhysicalSize(g_desktop_window->GetActualPhysicalWidth(),
                                                     g_desktop_window->GetActualPhysicalHeight());
  }
#endif
  if (last_synced_res != res_idx) {
    float scale = 1.0f;
    switch (res_idx) {
      case kRes180p:  scale = 0.25f; break;
      case kRes360p:  scale = 0.50f; break;
      case kRes540p:  scale = 0.75f; break;
      case kRes720p:  scale = 1.00f; break;
      case kRes1080p: scale = 1.50f; break;
      case kRes1440p: scale = 2.00f; break;
      case kRes4K:    scale = 3.00f; break;
#if !REX_PLATFORM_IOS
      case kResWindowMatched: {
        uint32_t wh = g_desktop_window ? g_desktop_window->GetActualPhysicalHeight() : 720u;
        uint32_t ww = g_desktop_window ? g_desktop_window->GetActualPhysicalWidth() : 1280u;
        uint32_t fit_h = std::min(wh, (ww * 9u + 8u) / 16u);
        scale = std::clamp(float(fit_h) / 720.0f, 0.25f, 3.0f);
        break;
      }
#endif
    }
    peggle2::native_renderer::SetResolutionScaleOption(res_idx);
    rex::ui::Presenter::SetResolutionScale(scale);
    rex::ui::Presenter::RefreshGuestOutputPaintConfig();
    last_synced_res = res_idx;
  }

  int tex_idx = g_opt_tex.load(std::memory_order_relaxed);
#if REX_PLATFORM_IOS
  static bool s_last_lp_075 = false;
  if (lp_075 != s_last_lp_075) {
    last_synced_tex = -1;
    s_last_lp_075 = lp_075;
  }
  const int effective_tex_idx = lp_075 ? 0 : tex_idx;
#else
  const int effective_tex_idx = tex_idx;
#endif
  if (last_synced_tex != effective_tex_idx) {
    ApplyTexFilterSetting(effective_tex_idx, false);
    last_synced_tex = effective_tex_idx;
  }

  int audio_idx = g_opt_audio.load(std::memory_order_relaxed);
  if (last_synced_audio != audio_idx) {
    rex::cvar::SetFlagByName("audio_safe_sync", (audio_idx == kAudioSafe) ? "true" : "false");
    last_synced_audio = audio_idx;
  }

  static bool s_has_prev_vdswap = false;
  static auto s_prev_vdswap = std::chrono::steady_clock::now();
  auto now = std::chrono::steady_clock::now();
  if (s_has_prev_vdswap) {
    float elapsed_ms = std::chrono::duration<float, std::milli>(now - s_prev_vdswap).count();
    g_guest_ft_window.Push(elapsed_ms);
  }
  s_prev_vdswap = now;
  s_has_prev_vdswap = true;

  g_vdswap_calls.fetch_add(1, std::memory_order_relaxed);
  rex::SetGuestLastPC(0x8261FE50u);
  rex::SetGuestLastLR(static_cast<uint32_t>(ctx.lr));
  rex::SetGuestThreadState(1);
  rex::RecordGuestTick();
  rex::ui::Presenter::SetExternalGuestPacerActive(true);
  __imp__sub_8261FE50(ctx, base);
  peggle2::native_renderer::OnGuestDeviceSwap(ctx, base);

  // Authoritative unconditional monotonic 60.0 Hz guest frame boundary across all modes.
  const float hook_sleep_ms = PaceGuestHook60Hz();
  rex::ui::Presenter::RecordExternalGuestPacerSleepMs(hook_sleep_ms);
}

// ---------------------------------------------------------------------------
// Guest D3D Ringbuffer GPU Timeout Guard (0x82628988)
// Prevents Xbox D3D from latching device-hung (bit 0x02 at dev+11069) on >2s
// cold PSO/shader stalls and freezing display updates while audio/input live on.
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_82628988);
extern "C" REX_FUNC(sub_82628988) {
  REX_FUNC_PROLOGUE();
  const uint32_t dev_ptr = ctx.r3.u32;
  const uint32_t count =
      g_guest_gpu_timeout_count.fetch_add(1, std::memory_order_relaxed) + 1;
  if (count <= 8 || (count % 30) == 0) {
    uint32_t rb_read_ptr = 0;
    uint32_t rb_write_ptr = 0;
    if (dev_ptr) {
      const uint32_t wb_ptr = REX_LOAD_U32(dev_ptr + 11024);
      rb_write_ptr = REX_LOAD_U32(dev_ptr + 11036);
      if (wb_ptr) {
        rb_read_ptr = REX_LOAD_U32(wb_ptr);
      }
    }
    std::printf("[GPU_TIMEOUT] Guest sub_82628988 #%u (lr=0x%08X dev=0x%08X read=0x%X write=0x%X) - resetting wait without latching hung\n",
                count, static_cast<uint32_t>(ctx.lr), dev_ptr, rb_read_ptr, rb_write_ptr);
    std::fflush(stdout);
  }
  ctx.r3.u64 = 0;
}

// ---------------------------------------------------------------------------
// Simulation Update Hooks (0x8242F2C8 / 0x8243CE30)
// Retail 30 FPS console loop (sub_8242F8A8 @ 0x8242F9BC) runs two 60 Hz steps per swap;
// at 60 Hz swaps the second step must run only as a wall-clock catch-up to keep 1.00x speed.
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_8242F2C8);
extern "C" REX_FUNC(sub_8242F2C8) {
  REX_FUNC_PROLOGUE();
  ScopedMainThreadStage stage_guard("sub_8242F2C8");
  g_hook_total_calls.fetch_add(1, std::memory_order_relaxed);
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  if (lr == 0x8242F9D4u) {
    const bool run_second = PaceGuestSimSecondStep();
    g_run_second_sim_step.store(run_second, std::memory_order_relaxed);
    // Drive g_vdswap_elapsed_ms too so asset-free CI builds match local regenerated builds.
    g_vdswap_elapsed_ms.store(run_second ? 33.333f : 16.667f, std::memory_order_relaxed);
  } else if (lr == 0x8242FA0Cu && !g_run_second_sim_step.load(std::memory_order_relaxed)) {
    ctx.r3.u64 = 1;
    return;
  }
  g_current_frame.fetch_add(1, std::memory_order_relaxed);
  g_f2c8_updates.fetch_add(1, std::memory_order_relaxed);
  rex::SetGuestLastPC(0x8242F2C8u);
  rex::SetGuestLastLR(lr);
  rex::SetGuestThreadState(1);
  rex::RecordGuestTick();
  __imp__sub_8242F2C8(ctx, base);
}

DECLARE_REX_FUNC(sub_8243CE30);
extern "C" REX_FUNC(sub_8243CE30) {
  REX_FUNC_PROLOGUE();
  ScopedMainThreadStage stage_guard("sub_8243CE30");
  const uint32_t lr = static_cast<uint32_t>(ctx.lr);
  if (lr == 0x8242FA34u && !g_run_second_sim_step.load(std::memory_order_relaxed)) {
    const uint32_t wm = ctx.r3.u32;
    ctx.r3.u64 = (wm >= 0x40000000u && wm < 0x80000000u) ? REX_LOAD_U8(wm + 40) : 0;
    return;
  }
  __imp__sub_8243CE30(ctx, base);
}

// ---------------------------------------------------------------------------
// RakNet Startup & Socket Error Telemetry Hooks
// ---------------------------------------------------------------------------
#define PEGGLE_WRAP_NET_FAIL(fn_name, fail_cond)                             \
  DECLARE_REX_FUNC(fn_name);                                                 \
  extern "C" REX_FUNC(fn_name) {                                             \
    REX_FUNC_PROLOGUE();                                                     \
    const uint32_t caller_lr = static_cast<uint32_t>(ctx.lr);                \
    __imp__##fn_name(ctx, base);                                             \
    const int32_t rc = ctx.r3.s32;                                           \
    if (fail_cond) {                                                         \
      char msg[96];                                                          \
      std::snprintf(msg, sizeof(msg), "NET: %s ret=%d lr=0x%08x", #fn_name,  \
                    rc, caller_lr);                                          \
      rex::RecordKernelFail(msg);                                            \
    }                                                                        \
  }

PEGGLE_WRAP_NET_FAIL(sub_822ECF80, rc != 0)
PEGGLE_WRAP_NET_FAIL(sub_822FC338, rc != 0)
PEGGLE_WRAP_NET_FAIL(sub_822FC130, rc != 0)
PEGGLE_WRAP_NET_FAIL(sub_822FC718, rc < 0)
#undef PEGGLE_WRAP_NET_FAIL

// ---------------------------------------------------------------------------
// Win32 Icon & "Locate Your ISO / Game Data" Helpers
// ---------------------------------------------------------------------------
#ifdef _WIN32
static HANDLE g_app_big_icon = nullptr;
static HANDLE g_app_sm_icon = nullptr;
static std::atomic<HWND> g_app_hwnd{nullptr};

static HWND EnsureAppWindowIcon() {
  HWND hwnd = g_app_hwnd.load(std::memory_order_acquire);
  if (!hwnd || !IsWindow(hwnd)) {
    struct FindCtx { DWORD pid; HWND found; } ctx{GetCurrentProcessId(), nullptr};
    EnumWindows([](HWND hw, LPARAM lp) -> BOOL {
      auto* c = reinterpret_cast<FindCtx*>(lp);
      DWORD pid = 0;
      GetWindowThreadProcessId(hw, &pid);
      if (pid == c->pid && IsWindowVisible(hw) && GetWindow(hw, GW_OWNER) == nullptr) {
        RECT r{};
        if (GetWindowRect(hw, &r) && (r.right - r.left) > 200 && (r.bottom - r.top) > 200) {
          c->found = hw;
          return FALSE;
        }
      }
      return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    hwnd = ctx.found;
    g_app_hwnd.store(hwnd, std::memory_order_release);
    if (hwnd) {
      HINSTANCE hinst = GetModuleHandleW(nullptr);
      if (!g_app_big_icon) {
        g_app_big_icon = LoadImageW(hinst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON),
                                    LR_DEFAULTCOLOR | LR_SHARED);
      }
      if (!g_app_sm_icon) {
        g_app_sm_icon = LoadImageW(hinst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                   LR_DEFAULTCOLOR | LR_SHARED);
      }
      if (g_app_big_icon) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_app_big_icon));
      if (g_app_sm_icon)  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_app_sm_icon));
    }
  }
  return hwnd;
}
#else
static void EnsureAppWindowIcon() {}
#endif

struct LocateGameState {
  std::atomic<bool> active{false};
  bool mid_session = false;
  rex::PathConfig defaults;
  std::function<void(rex::PathConfig)> resume;
  char path_buf[1024]{};
  bool needs_validate = true;
  bool valid = false;
  std::filesystem::path resolved_path;
  std::string status;
};

static LocateGameState g_locate_state;
static std::string g_cli_positional_game;

static bool EqualsCaseInsensitive(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) return false;
  }
  return true;
}

static bool HasExtractedGameFiles(const std::filesystem::path& dir) {
  std::error_code ec;
  if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return false;
  if (std::filesystem::exists(dir / "Default.xex", ec) ||
      std::filesystem::exists(dir / "default.xex", ec) ||
      std::filesystem::exists(dir / "main.rsb", ec)) {
    return true;
  }
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (!entry.is_regular_file(ec)) continue;
    const std::string fname = entry.path().filename().string();
    if (EqualsCaseInsensitive(fname, "default.xex") ||
        EqualsCaseInsensitive(fname, "main.rsb")) {
      return true;
    }
  }
  return false;
}

static bool IsXboxIsoFile(const std::filesystem::path& p) {
  std::error_code ec;
  if (p.empty() || !std::filesystem::is_regular_file(p, ec) ||
      !EqualsCaseInsensitive(p.extension().string(), ".iso")) {
    return false;
  }
  std::ifstream f(p, std::ios::binary);
  if (!f.is_open()) return false;
  static constexpr uint64_t kGdfxOffsets[] = {
      0x00000000ULL, 0x0000FB20ULL, 0x00020600ULL, 0x02080000ULL, 0x0FD90000ULL,
  };
  static constexpr char kGdfxMagic[] = "MICROSOFT*XBOX*MEDIA";
  char buf[20]{};
  for (uint64_t off : kGdfxOffsets) {
    f.clear();
    f.seekg(static_cast<std::streamoff>(off + 32ULL * 2048ULL), std::ios::beg);
    if (f.read(buf, sizeof(buf)) && std::memcmp(buf, kGdfxMagic, sizeof(buf)) == 0) {
      return true;
    }
  }
  return false;
}

static bool IsStfsContainerFile(const std::filesystem::path& p) {
  std::error_code ec;
  if (p.empty() || !std::filesystem::is_regular_file(p, ec)) return false;
  std::ifstream f(p, std::ios::binary);
  char magic[4]{};
  if (!f.read(magic, 4)) return false;
  return std::memcmp(magic, "LIVE", 4) == 0 ||
         std::memcmp(magic, "PIRS", 4) == 0 ||
         std::memcmp(magic, "CON ", 4) == 0;
}

static std::filesystem::path NormalizeGameSourceCandidate(std::filesystem::path p) {
  std::error_code ec;
  if (std::filesystem::is_regular_file(p, ec) &&
      EqualsCaseInsensitive(p.filename().string(), "default.xex")) {
    return p.parent_path();
  }
  return p;
}

static bool IsValidGameDataPath(const std::filesystem::path& p) {
  if (p.empty()) return false;
  if (HasExtractedGameFiles(p)) return true;
  if (IsXboxIsoFile(p)) return true;
  return IsStfsContainerFile(p);
}

static std::filesystem::path FindValidGameInFolder(const std::filesystem::path& dir) {
  std::error_code ec;
  if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return {};
  if (HasExtractedGameFiles(dir)) return dir;
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
    if (entry.is_regular_file(ec)) files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end());
  for (const auto& fp : files) {
    if (IsXboxIsoFile(fp) || IsStfsContainerFile(fp)) return fp;
  }
  return {};
}

static void ValidateLocatePath(LocateGameState& st) {
  std::string raw(st.path_buf);
  while (!raw.empty() && (raw.front() == ' ' || raw.front() == '"' || raw.front() == '\t')) raw.erase(raw.begin());
  while (!raw.empty() && (raw.back() == ' ' || raw.back() == '"' || raw.back() == '\t' || raw.back() == '\r' || raw.back() == '\n')) raw.pop_back();

  st.valid = false;
  st.resolved_path.clear();
  if (raw.empty()) {
    st.status = "Select your Peggle 2 extracted folder, .iso, XBLA container, or Default.xex.";
    return;
  }

  std::error_code ec;
  std::filesystem::path p(raw);
  if (std::filesystem::is_regular_file(p, ec)) {
    std::string fname = p.filename().string();
    std::string ext = p.extension().string();
    if (EqualsCaseInsensitive(fname, "default.xex")) {
      p = p.parent_path();
    } else if (EqualsCaseInsensitive(ext, ".iso")) {
      if (IsXboxIsoFile(p)) {
        st.valid = true;
        st.resolved_path = std::filesystem::absolute(p, ec);
        st.status = "Valid Xbox 360 ISO image ready.";
      } else {
        st.status = "File does not contain a valid Xbox 360 GDFX header.";
      }
      return;
    } else if (IsStfsContainerFile(p)) {
      st.valid = true;
      st.resolved_path = std::filesystem::absolute(p, ec);
      st.status = "Valid Xbox 360 XBLA STFS container ready.";
      return;
    } else {
      st.status = "Unsupported file. Pick a .iso, XBLA container, Default.xex, or game folder.";
      return;
    }
  }

  if (HasExtractedGameFiles(p)) {
    st.valid = true;
    st.resolved_path = std::filesystem::absolute(p, ec);
    st.status = "Valid extracted Peggle 2 game folder.";
  } else if (std::filesystem::is_directory(p, ec)) {
    st.status = "Folder does not contain Default.xex or main.rsb.";
  } else {
    st.status = "Path does not exist.";
  }
}

#ifdef _WIN32
static std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return {};
  std::string out(static_cast<size_t>(n - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), n, nullptr, nullptr);
  return out;
}

static bool RunWin32FileOpenDialog(HWND owner, bool pick_folder, const wchar_t* title,
                                   std::string& out_path) {
  HRESULT hr_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  IFileOpenDialog* dlg = nullptr;
  bool picked = false;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                    (pick_folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    if (!pick_folder) {
      static constexpr COMDLG_FILTERSPEC kSpecs[] = {
          {L"Peggle 2 Game Files (*.iso; Default.xex; XBLA)", L"*.iso;default.xex;Default.xex;*.*"},
          {L"All Files (*.*)", L"*.*"},
      };
      dlg->SetFileTypes(2, kSpecs);
      dlg->SetFileTypeIndex(1);
    }
    dlg->SetTitle(title);
    if (SUCCEEDED(dlg->Show(owner))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR wpath = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &wpath)) && wpath) {
          out_path = WideToUtf8(wpath);
          picked = !out_path.empty();
          CoTaskMemFree(wpath);
        }
        item->Release();
      }
    }
    dlg->Release();
  }
  if (SUCCEEDED(hr_init)) CoUninitialize();
  return picked;
}

static bool BrowseForGameFile(HWND owner, std::string& out_path) {
  return RunWin32FileOpenDialog(owner, false,
                                L"Select Peggle 2 .ISO, XBLA Container, or Default.xex",
                                out_path);
}

static bool BrowseForGameFolder(HWND owner, std::string& out_path) {
  return RunWin32FileOpenDialog(owner, true, L"Select Extracted Peggle 2 Game Folder", out_path);
}

static void RestartWindowsAppWithToml() {
  wchar_t exe_path[MAX_PATH]{};
  if (GetModuleFileNameW(nullptr, exe_path, MAX_PATH) == 0) return;
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  if (CreateProcessW(exe_path, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::exit(0);
  }
}
#endif

static void SaveGameDataRootToToml(const std::filesystem::path& config_path,
                                   const std::filesystem::path& game_path) {
  if (config_path.empty()) return;
  std::string normalized = game_path.generic_string();
#if REX_PLATFORM_IOS
  const char* primary_key = "game_data_root";
#else
  const char* primary_key = "game_path";
  rex::cvar::SetFlagByName("game_path", normalized);
#endif
  UpdateTomlKeyLine(config_path, {"game_path", "game_data_root"},
                    std::string(primary_key) + " = \"" + normalized + "\"", true);
}

// ---------------------------------------------------------------------------
// In-Game ReXGlue Settings Overlay & Telemetry HUD (ImGui)
// ---------------------------------------------------------------------------
static const char* AimModeName(int mode) {
  static const char* const kNames[kAimModeCount] = {
      "Guest Turret Lock (1:1)",
      "Closed-Loop Stick Servo",
      "1:1 Mouse Delta",
      "Mobile Touch Slingshot",
  };
  return kNames[std::clamp(mode, 0, kAimModeCount - 1)];
}

static const char* MenuModeName(int mode) {
  static const char* const kNames[kMenuModeCount] = {
      "Click-to-Target",
      "Hover + Click (Direct)",
      "Hover Auto-Step (90ms)",
      "Wheel/Flick + Click Anywhere",
  };
  return kNames[std::clamp(mode, 0, kMenuModeCount - 1)];
}

static std::filesystem::path ResolveGameDataFolder(const std::filesystem::path& requested);

#ifdef _WIN32
static int CaptureWinThreadStackPcs(uint32_t tid, uint64_t* out_pcs, int max_frames) {
  if (tid == 0 || tid == static_cast<uint32_t>(GetCurrentThreadId()) || !out_pcs || max_frames <= 0) {
    return 0;
  }
  static HMODULE s_dbghelp = LoadLibraryW(L"dbghelp.dll");
  using FnSymSetOptions = DWORD(WINAPI*)(DWORD);
  using FnSymInit = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
  using FnStackWalk64 = BOOL(WINAPI*)(DWORD, HANDLE, HANDLE, LPSTACKFRAME64, PVOID,
                                      PREAD_PROCESS_MEMORY_ROUTINE64,
                                      PFUNCTION_TABLE_ACCESS_ROUTINE64,
                                      PGET_MODULE_BASE_ROUTINE64,
                                      PTRANSLATE_ADDRESS_ROUTINE64);
  static auto pSymSetOptions = s_dbghelp ? reinterpret_cast<FnSymSetOptions>(GetProcAddress(s_dbghelp, "SymSetOptions")) : nullptr;
  static auto pSymInitialize = s_dbghelp ? reinterpret_cast<FnSymInit>(GetProcAddress(s_dbghelp, "SymInitialize")) : nullptr;
  static auto pStackWalk64 = s_dbghelp ? reinterpret_cast<FnStackWalk64>(GetProcAddress(s_dbghelp, "StackWalk64")) : nullptr;
  static auto pSymFunctionTableAccess64 = s_dbghelp ? reinterpret_cast<PFUNCTION_TABLE_ACCESS_ROUTINE64>(GetProcAddress(s_dbghelp, "SymFunctionTableAccess64")) : nullptr;
  static auto pSymGetModuleBase64 = s_dbghelp ? reinterpret_cast<PGET_MODULE_BASE_ROUTINE64>(GetProcAddress(s_dbghelp, "SymGetModuleBase64")) : nullptr;
  static std::once_flag s_sym_once;
  if (pSymSetOptions && pSymInitialize) {
    std::call_once(s_sym_once, []() {
      pSymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
      pSymInitialize(GetCurrentProcess(), nullptr, TRUE);
    });
  }

  HANDLE thread = OpenThread(
      THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
  if (!thread) return 0;

  // Capture raw stack frames with zero heap allocations/locks while the target thread is suspended.
  int count = 0;
  if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(thread, &ctx)) {
#if defined(_M_AMD64) || defined(__x86_64__)
      constexpr DWORD kMachine = IMAGE_FILE_MACHINE_AMD64;
      STACKFRAME64 sf{};
      sf.AddrPC.Mode = AddrModeFlat;
      sf.AddrFrame.Mode = AddrModeFlat;
      sf.AddrStack.Mode = AddrModeFlat;
      sf.AddrPC.Offset = ctx.Rip;
      sf.AddrFrame.Offset = ctx.Rbp;
      sf.AddrStack.Offset = ctx.Rsp;
      out_pcs[count++] = ctx.Rip;
#else
      constexpr DWORD kMachine = IMAGE_FILE_MACHINE_ARM64;
      STACKFRAME64 sf{};
      sf.AddrPC.Mode = AddrModeFlat;
      sf.AddrFrame.Mode = AddrModeFlat;
      sf.AddrStack.Mode = AddrModeFlat;
      sf.AddrPC.Offset = ctx.Pc;
      sf.AddrFrame.Offset = ctx.Fp;
      sf.AddrStack.Offset = ctx.Sp;
      out_pcs[count++] = ctx.Pc;
#endif
      if (pStackWalk64 && pSymFunctionTableAccess64 && pSymGetModuleBase64) {
        const HANDLE proc = GetCurrentProcess();
        while (count < max_frames &&
               pStackWalk64(kMachine, proc, thread, &sf, &ctx, nullptr,
                            pSymFunctionTableAccess64, pSymGetModuleBase64, nullptr)) {
          if (sf.AddrPC.Offset == 0) break;
          if (sf.AddrPC.Offset != out_pcs[0] || count > 1) {
            out_pcs[count++] = sf.AddrPC.Offset;
          }
        }
      }
    }
    ResumeThread(thread);
  }
  CloseHandle(thread);
  return count;
}

static void WriteResolvedWinStack(FILE* f, const char* label, const uint64_t* pcs, int count) {
  if (!f) return;
  std::fprintf(f, "%s (%d frames):\n", label, count);
  HMODULE dbghelp = GetModuleHandleW(L"dbghelp.dll");
  using FnSymFromAddr = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFO);
  auto pSymFromAddr = dbghelp ? reinterpret_cast<FnSymFromAddr>(GetProcAddress(dbghelp, "SymFromAddr")) : nullptr;
  const HANDLE proc = GetCurrentProcess();
  alignas(SYMBOL_INFO) unsigned char sym_buf[sizeof(SYMBOL_INFO) + 256]{};
  auto* sym = reinterpret_cast<SYMBOL_INFO*>(sym_buf);
  sym->SizeOfStruct = sizeof(SYMBOL_INFO);
  sym->MaxNameLen = 255;

  for (int i = 0; i < count; ++i) {
    const uint64_t pc = pcs[i];
    HMODULE mod = nullptr;
    char mod_name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(static_cast<uintptr_t>(pc)), &mod) &&
        mod) {
      GetModuleFileNameA(mod, mod_name, sizeof(mod_name));
      if (const char* slash = std::strrchr(mod_name, '\\')) {
        std::memmove(mod_name, slash + 1, std::strlen(slash + 1) + 1);
      }
    }
    DWORD64 disp = 0;
    if (pSymFromAddr && pSymFromAddr(proc, pc, &disp, sym)) {
      std::fprintf(f, "  #%02d 0x%016llX %s!%s+0x%llX\n", i, static_cast<unsigned long long>(pc),
                   mod_name, sym->Name, static_cast<unsigned long long>(disp));
    } else {
      const uint64_t rel = mod ? (pc - reinterpret_cast<uintptr_t>(mod)) : pc;
      std::fprintf(f, "  #%02d 0x%016llX %s+0x%llX\n", i, static_cast<unsigned long long>(pc),
                   mod_name, static_cast<unsigned long long>(rel));
    }
  }
}
#endif

static void WriteGuestHangLog(const rex::RexBootTelemetrySnapshot& boot_tel, uint64_t stall_ms,
                              uint64_t total_hooks, bool is_gpu_stall,
                              bool is_manual_dump = false) {
  rex::system::CommandProcessorHangState cp{};
  bool has_cp = false;
  if (auto* rt = rex::Runtime::instance()) {
    if (auto* gs = rt->graphics_system()) {
      has_cp = gs->GetCommandProcessorHangState(cp);
    }
  }

  RexScreenWatcherStatus sw_st{};
  std::vector<RexCandidateButton> sw_cands;
  rex_monitor::GetScreenWatcherState(sw_st, sw_cands);
  const int64_t now_ms_log = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count();
  const int64_t sw_stale_ms =
      (sw_st.last_hash_change_ms > 0)
          ? (now_ms_log - static_cast<int64_t>(sw_st.last_hash_change_ms))
          : ((sw_st.last_update_ms > 0) ? (now_ms_log - static_cast<int64_t>(sw_st.last_update_ms))
                                        : -1);
  const int64_t sw_sample_age_ms =
      (sw_st.last_update_ms > 0) ? (now_ms_log - static_cast<int64_t>(sw_st.last_update_ms)) : -1;

#ifdef _WIN32
  uint64_t main_pcs[24]{};
  uint64_t cp_pcs[24]{};
  const uint32_t main_tid = g_main_xthread_tid.load(std::memory_order_relaxed);
  const uint32_t cp_tid = static_cast<uint32_t>(cp.worker_os_tid);
  const int main_frames = CaptureWinThreadStackPcs(main_tid, main_pcs, 24);
  const int cp_frames = (has_cp && cp_tid != 0) ? CaptureWinThreadStackPcs(cp_tid, cp_pcs, 24) : 0;
#endif

  std::filesystem::path log_path = GetWritableAppDirectory() / "peggle2_hang.log";
  FILE* f = nullptr;
#ifdef _WIN32
  _wfopen_s(&f, log_path.wstring().c_str(), L"w");
#else
  f = std::fopen(log_path.string().c_str(), "w");
#endif
  if (!f) {
    f = std::fopen("peggle2_hang.log", "w");
  }
  if (!f) return;

  const char* stage = g_main_xthread_stage.load(std::memory_order_acquire);
  const char* state_name = rex::GetGuestThreadStateName(boot_tel.guest_state);
  const char* report_kind =
      is_manual_dump ? "Manual Diagnostic (F9)" : (is_gpu_stall ? "GPU Stall" : "Guest Hang");
  std::fprintf(f,
               "Peggle 2 %s Report (Build=%s RT=%s API=%s EDRAM=%s)\n"
               "StallMs=%llu | TotalHooks=%llu | VdSwaps=%llu | GpuSwaps=%llu | IssueSwaps=%llu | GuestGpuTimeouts=%u | Screen=%u\n"
               "MainXThread: State=%s%s | Stage=%s | GuestPC=0x%08X | GuestLR=0x%08X | Ticks=%llu | VBlanks=%llu\n",
               report_kind,
               GetAppBuildSha(), rex::GetRuntimeBuildTag(),
#if !REX_PLATFORM_IOS
               GetActiveGraphicsApiName(),
#else
               "Metal",
#endif
               rex::ui::Presenter::GetActiveEdramPathName(),
               static_cast<unsigned long long>(stall_ms),
               static_cast<unsigned long long>(total_hooks),
               static_cast<unsigned long long>(boot_tel.vd_swaps),
               static_cast<unsigned long long>(cp.refresh_guest_output_count),
               static_cast<unsigned long long>(cp.issue_swap_count),
               g_guest_gpu_timeout_count.load(std::memory_order_relaxed),
               static_cast<unsigned>(rex_monitor::GetCurrentScreenId()),
               state_name, boot_tel.gpu_fence_wait ? "+GPUWait" : "",
               stage ? stage : "unknown",
               boot_tel.guest_pc, boot_tel.guest_lr,
               static_cast<unsigned long long>(boot_tel.guest_ticks),
               static_cast<unsigned long long>(boot_tel.vblanks));

#if !REX_PLATFORM_IOS
  const auto nt_log = rex::ui::Presenter::GetNativeRendererTelemetry();
  if (nt_log.active) {
    std::fprintf(f,
                 "NativeRenderer: driver=%s bypass=%d draws=%u %ux%u ms=%.2f err=%s reason=%s\n",
                 nt_log.driver_name[0] ? nt_log.driver_name : "none",
                 nt_log.bypass_effective ? 1 : 0, nt_log.total_draws,
                 nt_log.output_width, nt_log.output_height, nt_log.native_frame_ms,
                 nt_log.last_error[0] ? nt_log.last_error : "none",
                 nt_log.bypass_fallback_reason[0] ? nt_log.bypass_fallback_reason : "none");
  }
#endif
  std::fprintf(f,
               "GpuRates: Draws=%u/s Res=%u/s Early=%llu (%s) Tmo=%llu Lost=%d Removed=0x%08X | "
               "Frontbuffer=0x%08X (%ux%u) | Totals: Draws=%llu Resolves=%llu\n"
               "ScreenWatcher: seq=%llu hash=0x%08X screen=%s cand=%zu motion=%.1f%% stale_ms=%lld sample_age_ms=%lld hl=%s tgt=%s\n"
               "InputState: active=%d ctrl=%d in_vp=%d nx=%.3f ny=%.3f primary=%d buttons=0x%04X menu_open=%d\n",
               cp.gpu_draws_per_sec, cp.gpu_resolves_per_sec,
               static_cast<unsigned long long>(cp.issue_swap_early_returns),
               cp.last_issue_swap_early_reason ? cp.last_issue_swap_early_reason : "none",
               static_cast<unsigned long long>(cp.fence_timeout_count),
               cp.device_lost ? 1 : 0, cp.device_removed_reason,
               cp.last_frontbuffer_ptr, cp.last_frontbuffer_width, cp.last_frontbuffer_height,
               static_cast<unsigned long long>(cp.gpu_draw_count),
               static_cast<unsigned long long>(cp.gpu_resolve_count),
               static_cast<unsigned long long>(sw_st.last_frame_seq), sw_st.pixel_hash,
               sw_st.screen_name[0] ? sw_st.screen_name : "UNKNOWN", sw_cands.size(),
               sw_st.motion_pct, static_cast<long long>(sw_stale_ms),
               static_cast<long long>(sw_sample_age_ms),
               sw_st.has_highlight ? sw_st.hl_name : "none",
               sw_st.has_target ? sw_st.target_name : "None",
               g_input_debug_game_active.load(std::memory_order_relaxed) ? 1 : 0,
               g_input_debug_ctrl_active.load(std::memory_order_relaxed) ? 1 : 0,
               g_input_debug_cursor_valid.load(std::memory_order_relaxed) ? 1 : 0,
               g_input_debug_cursor_nx.load(std::memory_order_relaxed),
               g_input_debug_cursor_ny.load(std::memory_order_relaxed),
               g_input_debug_primary_down.load(std::memory_order_relaxed) ? 1 : 0,
               static_cast<unsigned int>(g_input_debug_buttons.load(std::memory_order_relaxed)),
               g_menu_open.load(std::memory_order_relaxed) ? 1 : 0);

  const uint32_t total_imp = boot_tel.last_import_count;
  const uint32_t start_imp = (total_imp > 8u) ? (total_imp - 8u) : 0u;
  std::fprintf(f, "LastKernelImports (%u shown):\n", total_imp - start_imp);
  for (uint32_t i = start_imp; i < total_imp; ++i) {
    const auto& imp = boot_tel.last_imports[i];
    std::fprintf(f, "  [%u] %s(r3=0x%08X, r4=0x%08X) -> 0x%08X\n", i - start_imp,
                 imp.name ? imp.name : "?", imp.r3, imp.r4, imp.return_value);
  }

  if (has_cp) {
    std::fprintf(f,
                 "CommandProcessor: Stage=%s | read_ptr=0x%X | write_ptr=0x%X | paused=%d | "
                 "frame_open=%d | in_wait_reg_mem=%d (addr=0x%08X) | in_readback=%d | pending_fns=%u | "
                 "sub_cur=%llu | sub_done=%llu | fence_timeouts=%llu | device_lost=%d | "
                 "device_removed=0x%08X | issue_swaps=%llu | gpuswaps=%llu\n",
                 cp.worker_stage ? cp.worker_stage : "?",
                 cp.read_ptr, cp.write_ptr, cp.paused ? 1 : 0, cp.frame_open ? 1 : 0,
                 cp.in_wait_reg_mem ? 1 : 0, cp.wait_reg_addr, cp.in_readback ? 1 : 0,
                 cp.pending_fns_count,
                 static_cast<unsigned long long>(cp.submission_current),
                 static_cast<unsigned long long>(cp.submission_completed),
                 static_cast<unsigned long long>(cp.fence_timeout_count),
                 cp.device_lost ? 1 : 0,
                 cp.device_removed_reason,
                 static_cast<unsigned long long>(cp.issue_swap_count),
                 static_cast<unsigned long long>(cp.refresh_guest_output_count));
    std::fprintf(
        f,
        "SwapBinding: fb=0x%08X | tex=0x%llX | scaled=%d | upd_sub=%llu | cur_sub=%llu\n"
        "RecentResolves (%u):\n",
        cp.last_frontbuffer_ptr, static_cast<unsigned long long>(cp.swap_texture_ptr),
        cp.swap_is_scaled ? 1 : 0, static_cast<unsigned long long>(cp.swap_last_updated_sub),
        static_cast<unsigned long long>(cp.submission_current), cp.recent_resolve_count);
    for (uint32_t i = 0; i < cp.recent_resolve_count && i < 4u; ++i) {
      const auto& r = cp.recent_resolves[i];
      std::fprintf(
          f,
          "  [%u] dest=0x%08X size=0x%X edram=0x%X fmt=%u depth=%d skip=%d (%s) scaled=%d res=0x%llX\n",
          i, r.dest_base, r.dest_size, r.edram_base, r.format, r.is_depth ? 1 : 0,
          r.was_skipped ? 1 : 0, r.skip_reason ? r.skip_reason : "none", r.wrote_scaled ? 1 : 0,
          static_cast<unsigned long long>(r.target_resource_ptr));
    }
  }

#ifdef _WIN32
  WriteResolvedWinStack(f, "Main XThread Stack", main_pcs, main_frames);
  WriteResolvedWinStack(f, "CommandProcessor::WorkerThreadMain Stack", cp_pcs, cp_frames);
#endif
  std::fflush(f);
  std::fclose(f);
  std::printf("[WATCHDOG] %s logged to %s | Draws=%u/s Res=%u/s Early=%llu Tmo=%llu Lost=%d hash=0x%08X hr=0x%08X\n",
              report_kind, log_path.string().c_str(),
              cp.gpu_draws_per_sec, cp.gpu_resolves_per_sec,
              static_cast<unsigned long long>(cp.issue_swap_early_returns),
              static_cast<unsigned long long>(cp.fence_timeout_count),
              cp.device_lost ? 1 : 0, sw_st.pixel_hash, cp.device_removed_reason);
  std::fflush(stdout);
}

static void UpdateGuestHangWatchdog(const rex::RexBootTelemetrySnapshot& boot_tel) {
  const int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now().time_since_epoch())
                             .count();
  static bool s_initialized = false;
  static uint64_t s_prev_hook = 0;
  static uint64_t s_prev_vdswap = 0;
  static int64_t s_last_progress_ms = 0;
  static uint64_t s_prev_gpuswap = 0;
  static uint64_t s_prev_native_swaps = 0;
  static bool s_prev_native_bypass = false;
  static uint64_t s_vdswap_at_gpu_progress = 0;
  static int64_t s_last_gpu_progress_ms = 0;
  static int64_t s_last_cp_poll_ms = 0;
  static rex::system::CommandProcessorHangState s_cached_cp{};
  static bool s_has_cached_cp = false;
  static int64_t s_last_sw_poll_ms = 0;
  static RexScreenWatcherStatus s_cached_sw{};
  static bool s_has_cached_sw = false;
  static bool s_logged_hang = false;
  static bool s_logged_stale_frame = false;

  const uint64_t cur_hook = g_hook_total_calls.load(std::memory_order_relaxed);
  bool trigger_manual_dump = g_manual_diag_requested.exchange(false, std::memory_order_acq_rel);
#ifdef _WIN32
  {
    static bool s_prev_f9_ui = false;
    HWND fg = GetForegroundWindow();
    DWORD fg_pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &fg_pid);
    HWND app_hwnd = g_app_hwnd.load(std::memory_order_acquire);
    const bool active = (fg_pid == GetCurrentProcessId()) ||
                        (app_hwnd && fg && (fg == app_hwnd || GetAncestor(fg, GA_ROOTOWNER) == app_hwnd));
    const bool down = active && ((GetAsyncKeyState(VK_F9) & 0x8000) != 0);
    if (down && !s_prev_f9_ui) {
      trigger_manual_dump = true;
    }
    s_prev_f9_ui = down;
  }
#endif
  if (trigger_manual_dump) {
    WriteGuestHangLog(boot_tel, 0, cur_hook, false, true);
    g_manual_dump_flash_until_ms.store(now_ms + 2500, std::memory_order_relaxed);
  }

  if (boot_tel.boot_stage < 5 || rex::IsAppBackgroundPaused() ||
      g_locate_state.active.load(std::memory_order_acquire)) {
    s_initialized = false;
    s_has_cached_cp = false;
    s_has_cached_sw = false;
    s_logged_hang = false;
    s_logged_stale_frame = false;
    g_guest_hang_detected.store(false, std::memory_order_relaxed);
    g_hang_is_gpu_stall.store(false, std::memory_order_relaxed);
    return;
  }

  const uint64_t cur_vdswap = boot_tel.vd_swaps;
  if (!s_initialized) {
    s_initialized = true;
    s_prev_hook = cur_hook;
    s_prev_vdswap = cur_vdswap;
    s_last_progress_ms = now_ms;
    s_vdswap_at_gpu_progress = cur_vdswap;
    s_last_gpu_progress_ms = now_ms;
    s_logged_hang = false;
    g_guest_hang_detected.store(false, std::memory_order_relaxed);
    g_hang_is_gpu_stall.store(false, std::memory_order_relaxed);
    return;
  }

  if (cur_hook != s_prev_hook || cur_vdswap != s_prev_vdswap) {
    s_prev_hook = cur_hook;
    s_prev_vdswap = cur_vdswap;
    s_last_progress_ms = now_ms;
  }

  bool gpu_stall = false;
  int64_t gpu_stall_ms = 0;
#if !REX_PLATFORM_IOS
  const auto nt_wd = rex::ui::Presenter::GetNativeRendererTelemetry();
  const bool native_bypass = (nt_wd.active && nt_wd.bypass_effective);
#else
  const bool native_bypass = false;
#endif
  if (native_bypass != s_prev_native_bypass) {
    s_prev_native_bypass = native_bypass;
    s_vdswap_at_gpu_progress = cur_vdswap;
    s_last_gpu_progress_ms = now_ms;
  }
#ifdef _WIN32
  if (native_bypass) {
#if !REX_PLATFORM_IOS
    const bool nat_progressed = (cur_vdswap != s_prev_native_swaps);
    s_prev_native_swaps = cur_vdswap;
    if (cur_vdswap == s_vdswap_at_gpu_progress ||
        (nat_progressed && nt_wd.device_ready && !nt_wd.last_error[0])) {
      s_vdswap_at_gpu_progress = cur_vdswap;
      s_last_gpu_progress_ms = now_ms;
    } else {
      gpu_stall_ms = now_ms - s_last_gpu_progress_ms;
      gpu_stall = (gpu_stall_ms >= 2500);
    }
#endif
  } else {
    if ((now_ms - s_last_cp_poll_ms) >= 100 || !s_has_cached_cp) {
      s_last_cp_poll_ms = now_ms;
      if (auto* rt = rex::Runtime::instance()) {
        if (auto* gs = rt->graphics_system()) {
          s_has_cached_cp = gs->GetCommandProcessorHangState(s_cached_cp);
        }
      }
    }
    if (s_has_cached_cp) {
      g_rate_gpu_draws_hz.store(s_cached_cp.gpu_draws_per_sec, std::memory_order_relaxed);
      g_rate_gpu_resolves_hz.store(s_cached_cp.gpu_resolves_per_sec, std::memory_order_relaxed);
      g_gpu_early_returns.store(s_cached_cp.issue_swap_early_returns, std::memory_order_relaxed);
      g_gpu_fence_timeouts.store(s_cached_cp.fence_timeout_count, std::memory_order_relaxed);
      g_gpu_device_lost.store(s_cached_cp.device_lost ? 1 : 0, std::memory_order_relaxed);

      const uint64_t cur_gpuswap = s_cached_cp.refresh_guest_output_count;
      const bool swap_progressed = (cur_gpuswap != s_prev_gpuswap);
      s_prev_gpuswap = cur_gpuswap;
      const bool gpu_healthy =
          swap_progressed && (s_cached_cp.gpu_draws_per_sec > 0) &&
          (s_cached_cp.gpu_resolves_per_sec > 0) &&
          (s_cached_cp.issue_swap_early_returns == 0) && !s_cached_cp.device_lost;
      if (cur_vdswap == s_vdswap_at_gpu_progress || gpu_healthy) {
        s_vdswap_at_gpu_progress = cur_vdswap;
        s_last_gpu_progress_ms = now_ms;
      } else {
        gpu_stall_ms = now_ms - s_last_gpu_progress_ms;
        gpu_stall = (gpu_stall_ms >= 2500);
      }
    }
  }
#endif

  if ((now_ms - s_last_sw_poll_ms) >= 250 || !s_has_cached_sw) {
    s_last_sw_poll_ms = now_ms;
    std::vector<RexCandidateButton> unused_cands;
    rex_monitor::GetScreenWatcherState(s_cached_sw, unused_cands);
    s_has_cached_sw = true;
  }
  const int64_t sw_stale_ms =
      (s_has_cached_sw && s_cached_sw.has_pixel_frame && s_cached_sw.last_hash_change_ms > 0)
          ? (now_ms - static_cast<int64_t>(s_cached_sw.last_hash_change_ms))
          : -1;
#if !REX_PLATFORM_IOS
  const bool has_rendered_output =
      native_bypass ? nt_wd.bypass_effective
                    : (s_has_cached_cp && s_cached_cp.refresh_guest_output_count > 0);
#else
  const bool has_rendered_output =
      (s_has_cached_cp && s_cached_cp.refresh_guest_output_count > 0);
#endif
  if (s_has_cached_sw && s_cached_sw.screen_id == SCREEN_GAMEPLAY && sw_stale_ms >= 3000 &&
      has_rendered_output) {
    if (!s_logged_stale_frame) {
      s_logged_stale_frame = true;
      WriteGuestHangLog(boot_tel, static_cast<uint64_t>(sw_stale_ms), cur_hook, true);
    }
  } else {
    s_logged_stale_frame = false;
  }

  const int64_t guest_stall_ms = now_ms - s_last_progress_ms;
  const bool guest_stall = (guest_stall_ms >= 2500);
  if (!guest_stall && !gpu_stall) {
    s_logged_hang = false;
    g_guest_hang_detected.store(false, std::memory_order_relaxed);
    g_hang_is_gpu_stall.store(false, std::memory_order_relaxed);
    return;
  }

  if (guest_stall) {
    const char* state_name = rex::GetGuestThreadStateName(boot_tel.guest_state);
    const char* stage = g_main_xthread_stage.load(std::memory_order_acquire);
    {
      std::lock_guard<std::mutex> lock(g_hang_hud_mutex);
      std::snprintf(g_hang_hud_state, sizeof(g_hang_hud_state), "%s%s [%s]", state_name,
                    boot_tel.gpu_fence_wait ? "+GPUWait" : "", stage ? stage : "guest");
    }
    g_hang_is_gpu_stall.store(false, std::memory_order_relaxed);
    g_guest_hang_detected.store(true, std::memory_order_release);
    if (!s_logged_hang) {
      s_logged_hang = true;
      WriteGuestHangLog(boot_tel, static_cast<uint64_t>(guest_stall_ms), cur_hook, false);
    }
  } else {
    {
      std::lock_guard<std::mutex> lock(g_hang_hud_mutex);
#if !REX_PLATFORM_IOS
      if (native_bypass) {
        std::snprintf(g_hang_hud_state, sizeof(g_hang_hud_state),
                      "Native Draws=%u Err=%s Reason=%s", nt_wd.total_draws,
                      nt_wd.last_error[0] ? nt_wd.last_error : "none",
                      nt_wd.bypass_fallback_reason[0] ? nt_wd.bypass_fallback_reason : "none");
      } else
#endif
      {
        std::snprintf(g_hang_hud_state, sizeof(g_hang_hud_state),
                      "Draws=%u Res=%u Early=%llu Tmo=%llu Lost=%d hr=0x%08X Stage=%s",
                      s_cached_cp.gpu_draws_per_sec, s_cached_cp.gpu_resolves_per_sec,
                      static_cast<unsigned long long>(s_cached_cp.issue_swap_early_returns),
                      static_cast<unsigned long long>(s_cached_cp.fence_timeout_count),
                      s_cached_cp.device_lost ? 1 : 0, s_cached_cp.device_removed_reason,
                      s_cached_cp.worker_stage ? s_cached_cp.worker_stage : "?");
      }
    }
    g_hang_is_gpu_stall.store(true, std::memory_order_relaxed);
    g_guest_hang_detected.store(true, std::memory_order_release);
    if (!s_logged_hang) {
      s_logged_hang = true;
      WriteGuestHangLog(boot_tel, static_cast<uint64_t>(gpu_stall_ms), cur_hook, true);
    }
  }
}

class ReXGlueSettingsDialog : public rex::ui::ImGuiDialog {
 public:
  explicit ReXGlueSettingsDialog(rex::ui::ImGuiDrawer* imgui_drawer)
      : rex::ui::ImGuiDialog(imgui_drawer) {}

 protected:
  void OnDraw(ImGuiIO& io) override {
    EnsureAppWindowIcon();

    if (g_locate_state.active.load(std::memory_order_acquire)) {
      DrawLocateGameDialog(io);
      return;
    }

    static bool s_has_prev_host = false;
    static auto s_prev_host = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (s_has_prev_host) {
      float dt_ms = std::chrono::duration<float, std::milli>(now - s_prev_host).count();
      g_host_ft_window.Push(dt_ms);
    }
    s_prev_host = now;
    s_has_prev_host = true;

    const rex::RexBootTelemetrySnapshot boot_tel = rex::GetBootTelemetrySnapshot();
    UpdateGuestHangWatchdog(boot_tel);

    if (g_opt_ui_colliders.load(std::memory_order_relaxed) == kCollidersOn) {
      DrawUiColliderOverlay(io);
    }
    if (g_opt_hud.load(std::memory_order_relaxed) != kHudHidden) {
      const char* crash_sym = UpdateCrashDiagnostics(boot_tel);
      DrawTelemetryHud(io, boot_tel, crash_sym);
    }
    DrawCheatsBadgeOverlay(io);
    DrawMobileHudToggle(io);
    if (g_menu_open.load(std::memory_order_relaxed)) {
      DrawSettingsMenu(io);
    }
  }

 private:
  void DrawUiColliderOverlay(ImGuiIO& io) {
    RexGpuUiMonitorSnapshotMirror gpu{};
    static thread_local std::vector<RexGuestWidgetBox> guest_widgets;
    RexMonitorServoOutput servo{};
    rex_monitor::GetSnapshotForOverlay(gpu, guest_widgets, servo);

    RexScreenWatcherStatus sw{};
    static thread_local std::vector<RexCandidateButton> candidates;
    rex_monitor::GetScreenWatcherState(sw, candidates);

    float nx = g_hud_cursor_nx.load(std::memory_order_relaxed);
    float ny = g_hud_cursor_ny.load(std::memory_order_relaxed);
    bool cursor_valid = g_hud_cursor_valid.load(std::memory_order_relaxed);
    bool in_gp = rex_monitor::IsInGameplay() &&
                 (rex_monitor::GetCurrentScreenId() == SCREEN_GAMEPLAY);

    ViewportRect vp = Compute16x9Viewport(io.DisplaySize.x, io.DisplaySize.y);
    const bool menu_is_open = g_menu_open.load(std::memory_order_relaxed);
    ImDrawList* dl = menu_is_open ? ImGui::GetBackgroundDrawList()
                                  : ImGui::GetForegroundDrawList();
    if (!dl) return;

    int aim_mode = g_opt_mouse_aim.load(std::memory_order_relaxed);
    int menu_mode = g_opt_menu_mode.load(std::memory_order_relaxed);
    int input_style = g_opt_input_style.load(std::memory_order_relaxed);
    char hdr[320];
    snprintf(hdr, sizeof(hdr),
             "[ScreenWatcher 0.1s: %s | Cand:%zu | HL:%s (%.0f%%) | Motion:%.0f%%%s | Target:%s]",
             in_gp ? "GAMEPLAY" : (sw.screen_name[0] ? sw.screen_name : "UNKNOWN"),
             candidates.size(), sw.has_highlight ? sw.hl_name : "none",
             sw.has_highlight ? (sw.hl_gold_frac * 100.0f) : 0.0f,
             sw.motion_pct, sw.in_transition ? " TRANSITION" : "",
             sw.has_target ? sw.target_name : "None");
    ImVec2 hdr_sz = ImGui::CalcTextSize(hdr);
    float hx = vp.x + 0.5f * (vp.w - hdr_sz.x) - 10.0f;
    float hy = vp.y + 8.0f;
    dl->AddRectFilled(ImVec2(hx, hy), ImVec2(hx + hdr_sz.x + 20.0f, hy + hdr_sz.y + 8.0f),
                      IM_COL32(10, 14, 22, 200), 4.0f);
    dl->AddRect(ImVec2(hx, hy), ImVec2(hx + hdr_sz.x + 20.0f, hy + hdr_sz.y + 8.0f),
                IM_COL32(0, 230, 220, 210), 4.0f);
    dl->AddText(ImVec2(hx + 10.0f, hy + 4.0f), IM_COL32(120, 255, 240, 255), hdr);
    if (sw.in_transition) return;
    if (in_gp || sw.screen_id == SCREEN_GAMEPLAY) {
      guest_widgets.clear();
      candidates.clear();
      sw.has_target = sw.has_highlight = false;
    }

    // 1. Cyan wireframes: All active screen hitboxes on the current 0.1s classified screen.
    for (size_t i = 0; i < candidates.size(); ++i) {
      const auto& c = candidates[i];
      ImVec2 p0(vp.x + c.x0 * vp.w, vp.y + c.y0 * vp.h);
      ImVec2 p1(vp.x + c.x1 * vp.w, vp.y + c.y1 * vp.h);
      dl->AddRectFilled(p0, p1, IM_COL32(0, 210, 235, 22), 2.0f);
      dl->AddRect(p0, p1, IM_COL32(0, 235, 245, 220), 2.0f, 0, 1.8f);
      char clbl[56];
      snprintf(clbl, sizeof(clbl), "%s (Y:%.0f%% B:%.0f%%)", c.name[0] ? c.name : "BTN",
               c.gold_frac * 100.0f, c.blue_frac * 100.0f);
      dl->AddText(ImVec2(p0.x + 4.0f, p0.y + 2.0f), IM_COL32(0, 245, 255, 240), clbl);
    }

    // 2. Layer 1 Guest Widget bounds (when active).
    for (const auto& w : guest_widgets) {
      if (!w.has_bounds) continue;
      ImVec2 p0(vp.x + w.x0 * vp.w, vp.y + w.y0 * vp.h);
      ImVec2 p1(vp.x + w.x1 * vp.w, vp.y + w.y1 * vp.h);
      dl->AddRect(p0, p1, IM_COL32(100, 230, 170, 210), 2.0f, 0, 1.5f);
      char wlbl[64];
      snprintf(wlbl, sizeof(wlbl), "%s @%08X", w.label, w.guest_ptr);
      dl->AddText(ImVec2(p0.x + 4.0f, p0.y + 14.0f), IM_COL32(110, 240, 180, 230), wlbl);
    }

    // 3. Gameplay-only HUD & Playfield zones when turret is ticking.
    if (in_gp) {
      // Gameplay side panels are artwork, not menu targets.
      const auto& z = kGameplayZones[2];
      dl->AddRect(ImVec2(vp.x + z.x0 * vp.w, vp.y + z.y0 * vp.h),
                  ImVec2(vp.x + z.x1 * vp.w, vp.y + z.y1 * vp.h),
                  IM_COL32(80, 240, 130, 180));
    }

    // 4. Bright Green wireframe: HoveredButton under mouse cursor.
    if (sw.has_target) {
      ImVec2 g0(vp.x + sw.target_x0 * vp.w, vp.y + sw.target_y0 * vp.h);
      ImVec2 g1(vp.x + sw.target_x1 * vp.w, vp.y + sw.target_y1 * vp.h);
      dl->AddRectFilled(g0, g1, IM_COL32(40, 255, 80, 38), 3.0f);
      dl->AddRect(g0, g1, IM_COL32(40, 255, 80, 255), 3.0f, 0, 2.8f);
      char tlbl[48];
      snprintf(tlbl, sizeof(tlbl), "TARGET: %s", sw.target_name[0] ? sw.target_name : "BTN");
      dl->AddText(ImVec2(g0.x + 4.0f, g0.y + 16.0f), IM_COL32(80, 255, 110, 255), tlbl);
    }

    // 5. Bright Yellow wireframe: ActiveHighlightBox + Yellow -> Green steering line.
    if (sw.has_highlight) {
      ImVec2 h0(vp.x + sw.hl_x0 * vp.w, vp.y + sw.hl_y0 * vp.h);
      ImVec2 h1(vp.x + sw.hl_x1 * vp.w, vp.y + sw.hl_y1 * vp.h);
      dl->AddRectFilled(h0, h1, IM_COL32(255, 240, 20, 42), 3.0f);
      dl->AddRect(h0, h1, IM_COL32(255, 240, 20, 255), 3.0f, 0, 3.2f);
      char hlbl[48];
      snprintf(hlbl, sizeof(hlbl), "SELECTED: %s", sw.hl_name[0] ? sw.hl_name : "BTN");
      dl->AddText(ImVec2(h0.x + 4.0f, h1.y - 16.0f), IM_COL32(255, 245, 50, 255), hlbl);

      if (sw.has_target) {
        ImVec2 h_mid(vp.x + sw.hl_u * vp.w, vp.y + sw.hl_v * vp.h);
        ImVec2 t_mid(vp.x + sw.target_u * vp.w, vp.y + sw.target_v * vp.h);
        dl->AddLine(h_mid, t_mid, IM_COL32(255, 240, 40, 255), 2.8f);
        dl->AddCircleFilled(h_mid, 4.5f, IM_COL32(255, 240, 40, 255), 12);
        dl->AddCircleFilled(t_mid, 5.0f, IM_COL32(40, 255, 80, 255), 12);
      }
    }

    if (cursor_valid) {
      float cx = vp.x + nx * vp.w;
      float cy = vp.y + ny * vp.h;
      if ((aim_mode == kAimTouchSlingshot || input_style == kInputMobileTouch) &&
          g_touch_dragging.load(std::memory_order_relaxed)) {
        dl->AddCircleFilled(ImVec2(cx, cy), 18.0f, IM_COL32(0, 255, 255, 65), 24);
        dl->AddCircle(ImVec2(cx, cy), 22.0f, IM_COL32(0, 255, 255, 255), 24, 2.8f);
        dl->AddCircleFilled(ImVec2(cx, cy), 5.0f, IM_COL32(200, 255, 255, 255), 16);
      } else {
        ImU32 ch_col = IM_COL32(255, 255, 90, 235);
        dl->AddCircle(ImVec2(cx, cy), 8.0f, ch_col, 16, 1.8f);
        dl->AddLine(ImVec2(cx - 13.0f, cy), ImVec2(cx + 13.0f, cy), ch_col, 1.5f);
        dl->AddLine(ImVec2(cx, cy - 13.0f), ImVec2(cx, cy + 13.0f), ch_col, 1.5f);
      }
    }
  }
  void DrawLocateGameDialog(ImGuiIO& io) {
    if (g_locate_state.needs_validate) {
      ValidateLocatePath(g_locate_state);
      g_locate_state.needs_validate = false;
    }

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(640, 0), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.95f);

    bool do_launch = false;
#if REX_PLATFORM_IOS
    if (rex_ios_is_game_picker_active()) {
      return;
    }
    if (ImGui::Begin("Peggle 2 - Game Files Required", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize)) {
      ImGui::TextWrapped(
          "Select an extracted Peggle 2 game folder, a .iso / XBLA file, or copy files into "
          "Files -> On My iPhone -> Peggle 2 -> game.");
      ImGui::Spacing();
      if (ImGui::Button("Select Game Source...", ImVec2(220, 44))) {
        rex_ios_present_game_picker(false, [](const std::string& chosen_path) {
          if (chosen_path.empty()) return;
          rex::PathConfig next_paths = g_locate_state.defaults;
          next_paths.game_data_root = std::filesystem::path(chosen_path);
          SaveGameDataRootToToml(next_paths.config_path, next_paths.game_data_root);
          rex_ios_init_vfs_case_map_for_path(chosen_path);
          auto resume_cb = std::move(g_locate_state.resume);
          g_locate_state.active.store(false, std::memory_order_release);
          if (resume_cb) {
            resume_cb(std::move(next_paths));
          }
        });
      }
      ImGui::SameLine();
      if (ImGui::Button("Retry", ImVec2(140, 44))) {
        std::filesystem::path rescanned = ResolveGameDataFolder({});
        std::string s = rescanned.string();
        snprintf(g_locate_state.path_buf, sizeof(g_locate_state.path_buf), "%s", s.c_str());
        ValidateLocatePath(g_locate_state);
        if (g_locate_state.valid) {
          rex_ios_init_vfs_case_map_for_path(s);
          do_launch = true;
        }
      }
    }
    ImGui::End();
#else
    if (ImGui::Begin("Locate Your Peggle 2 Game Source", nullptr,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize)) {
      ImGui::TextWrapped("Bring your own copy of Peggle 2 (Xbox 360). Choose an extracted folder containing Default.xex, or pick a .iso / XBLA STFS / Default.xex file.");
      ImGui::Spacing();
      ImGui::SetNextItemWidth(-1.0f);
      if (ImGui::InputText("##locate_path", g_locate_state.path_buf, sizeof(g_locate_state.path_buf))) {
        ValidateLocatePath(g_locate_state);
      }
      ImGui::Spacing();
#ifdef _WIN32
      if (ImGui::Button("Browse Folder...")) {
        std::string picked;
        if (BrowseForGameFolder(EnsureAppWindowIcon(), picked)) {
          snprintf(g_locate_state.path_buf, sizeof(g_locate_state.path_buf), "%s", picked.c_str());
          ValidateLocatePath(g_locate_state);
        }
      }
      ImGui::SameLine();
      if (ImGui::Button("Browse ISO / XEX / XBLA...")) {
        std::string picked;
        if (BrowseForGameFile(EnsureAppWindowIcon(), picked)) {
          snprintf(g_locate_state.path_buf, sizeof(g_locate_state.path_buf), "%s", picked.c_str());
          ValidateLocatePath(g_locate_state);
        }
      }
#endif
      ImGui::Spacing();
      ImVec4 status_col = g_locate_state.valid ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f) : ImVec4(1.0f, 0.65f, 0.30f, 1.0f);
      ImGui::TextColored(status_col, "%s", g_locate_state.status.c_str());
      ImGui::Separator();
      ImGui::Spacing();

      ImGui::BeginDisabled(!g_locate_state.valid);
      if (ImGui::Button(g_locate_state.mid_session ? "Save & Restart" : "Launch Game",
                        ImVec2(150, 0))) {
        do_launch = true;
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (g_locate_state.mid_session) {
        if (ImGui::Button("Cancel", ImVec2(100, 0))) {
          g_locate_state.active.store(false, std::memory_order_release);
          g_locate_state.mid_session = false;
        }
      } else if (ImGui::Button("Quit", ImVec2(100, 0))) {
#ifdef _WIN32
        if (HWND hwnd = EnsureAppWindowIcon()) {
          PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else {
          std::exit(0);
        }
#else
        std::exit(0);
#endif
      }
    }
    ImGui::End();
#endif

    if (do_launch) {
      rex::PathConfig next_paths = g_locate_state.defaults;
      next_paths.game_data_root = g_locate_state.resolved_path;
      const std::filesystem::path cfg_out =
          !next_paths.config_path.empty() ? next_paths.config_path : g_active_config_path;
      SaveGameDataRootToToml(cfg_out, next_paths.game_data_root);
      if (g_locate_state.mid_session) {
        g_locate_state.active.store(false, std::memory_order_release);
        g_locate_state.mid_session = false;
#ifdef _WIN32
        RestartWindowsAppWithToml();
#endif
      } else {
        g_active_game_source = next_paths.game_data_root;
        auto resume_cb = std::move(g_locate_state.resume);
        g_locate_state.active.store(false, std::memory_order_release);
        if (resume_cb) {
          resume_cb(std::move(next_paths));
        }
      }
    }
  }
  const char* UpdateCrashDiagnostics(const rex::RexBootTelemetrySnapshot& boot_tel) {
#if REX_PLATFORM_IOS
    static bool s_written = false;
    static uint32_t s_last_sig = 0;
    static uint64_t s_last_addr = 0;
    static uint64_t s_last_pc = 0;
    static std::string s_demangled_sym;
    if (boot_tel.fault_signal == 0 && boot_tel.fault_addr == 0) {
      return "-";
    }
    if (!s_written || s_last_sig != boot_tel.fault_signal ||
        s_last_addr != boot_tel.fault_addr || s_last_pc != boot_tel.fault_host_pc) {
      const std::string report = RexIosFormatCrashReport(boot_tel, &s_demangled_sym);
      const std::string docs = rex_ios_get_documents_dir();
      if (!docs.empty()) {
        RexIosWriteCrashReportFile(docs + "/last_crash.txt", report);
      }
      s_last_sig = boot_tel.fault_signal;
      s_last_addr = boot_tel.fault_addr;
      s_last_pc = boot_tel.fault_host_pc;
      s_written = true;
    }
    return s_demangled_sym.empty() ? "-" : s_demangled_sym.c_str();
#else
    return boot_tel.fault_sym[0] ? boot_tel.fault_sym : "-";
#endif
  }

  void DrawTelemetryHud(ImGuiIO& io, const rex::RexBootTelemetrySnapshot& boot_tel,
                        const char* crash_sym) {
    int hud_mode = g_opt_hud.load(std::memory_order_relaxed);
    if (hud_mode == kHudHidden) return;

    ImGui::SetNextWindowPos(ImVec2(14, 14), ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    if (!g_menu_open.load(std::memory_order_relaxed)) {
      flags |= ImGuiWindowFlags_NoInputs;
    }

    ImGui::SetNextWindowBgAlpha(0.70f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.2f, 1.0f, 0.2f, 1.0f)); // Bright green text
    if (ImGui::Begin("##TelemetryHUD", nullptr, flags)) {
      int fps_idx = g_target_fps_index.load(std::memory_order_relaxed);
      int vsync_idx = g_opt_vsync.load(std::memory_order_relaxed);
      int limiter_idx = g_opt_limiter.load(std::memory_order_relaxed);
      bool is_uncapped = !REX_PLATFORM_IOS &&
          ((fps_idx == kFpsUncapped) || (limiter_idx == kLimiterUncapped));

      float ren_fps = g_telemetry_rendered_fps.load(std::memory_order_relaxed);
      float host_fps = g_telemetry_host_fps.load(std::memory_order_relaxed);
      float sim_fps = g_telemetry_sim_fps.load(std::memory_order_relaxed);
      float speed = (sim_fps > 0.0f) ? (sim_fps / 60.0f) : 1.00f;
      float ren_ms = (ren_fps > 0.0f) ? (1000.0f / ren_fps) : 0.0f;
      float host_ms = (host_fps > 0.0f) ? (1000.0f / host_fps) : 0.0f;

      int res_idx = g_opt_res.load(std::memory_order_relaxed);
      uint32_t ren_w = 1280;
      uint32_t ren_h = 720;
      float ren_scale = 1.0f;
      switch (res_idx) {
        case kRes180p:  ren_w = 320;  ren_h = 180;  ren_scale = 0.25f; break;
        case kRes360p:  ren_w = 640;  ren_h = 360;  ren_scale = 0.50f; break;
        case kRes540p:  ren_w = 960;  ren_h = 540;  ren_scale = 0.75f; break;
        case kRes720p:  ren_w = 1280; ren_h = 720;  ren_scale = 1.00f; break;
        case kRes1080p: ren_w = 1920; ren_h = 1080; ren_scale = 1.50f; break;
        case kRes1440p: ren_w = 2560; ren_h = 1440; ren_scale = 2.00f; break;
        case kRes4K:    ren_w = 3840; ren_h = 2160; ren_scale = 3.00f; break;
#if !REX_PLATFORM_IOS
        case kResWindowMatched: {
          uint32_t ww = g_desktop_window ? g_desktop_window->GetActualPhysicalWidth() : 1280u;
          uint32_t wh = g_desktop_window ? g_desktop_window->GetActualPhysicalHeight() : 720u;
          ren_w = std::max(320u, std::min(ww, (wh * 16u + 4u) / 9u) & ~1u);
          ren_h = std::max(180u, ((ren_w * 9u + 8u) / 16u) & ~1u);
          ren_scale = float(ren_h) / 720.0f;
          break;
        }
#endif
      }
#if !REX_PLATFORM_IOS
      const auto nt_hud = rex::ui::Presenter::GetNativeRendererTelemetry();
    auto show_stages = [&] {
      rex::ui::ProfilingHudMetrics pm{};
      const bool valid = rex::ui::Presenter::GetActiveProfilingHudMetrics(pm);
      const float guest = g_guest_median_ms.load();
      ImGui::Text("ms Guest %.2f | Rec %.2f | Tex %.2f | Present %.2f | XenosBypass=%s",
                  guest, nt_hud.native_gpu_ms, peggle2::native_renderer::TextureCpuMs(),
                  valid ? pm.avg_present_ms : -1.f,
                  rex::ui::Presenter::IsBypassXenosPm4() ? "ON" : "OFF");
      if (vsync_idx == kVSyncOn && (guest > 25 || (valid && pm.avg_present_ms > 25)))
        ImGui::TextUnformatted("Over 25 ms: try Host Pacer to avoid half-rate VSync.");
    };
      if (nt_hud.active && nt_hud.bypass_effective && nt_hud.output_width > 0 && nt_hud.output_height > 0) {
        ren_w = nt_hud.output_width;
        ren_h = nt_hud.output_height;
        ren_scale = float(ren_h) / 720.0f;
      }
#endif
#if REX_PLATFORM_IOS
      if (rex::ui::Presenter::IsBypassXenosPm4()) {
        constexpr float scales[] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 3.f};
        ren_scale = scales[g_ios_effective_res.load()];
      } else {
        ren_scale = rex_ios_is_low_power_075x_active() ? 0.75f : 1.f;
      }
      ren_w = uint32_t(1280 * ren_scale);
      ren_h = uint32_t(720 * ren_scale);
#endif

      int aim_mode_hud = g_opt_mouse_aim.load(std::memory_order_relaxed);
      int menu_mode_hud = g_opt_menu_mode.load(std::memory_order_relaxed);
      const char* hud_hov = g_telemetry_hover_id.load(std::memory_order_relaxed);
      bool hud_in_gp = rex_monitor::IsInGameplay() &&
                       (rex_monitor::GetCurrentScreenId() == SCREEN_GAMEPLAY);
      RexGpuUiMonitorSnapshotMirror hud_gpu{};
      rex_monitor::PollGpuSnapshot(hud_gpu);
      RexScreenWatcherStatus hud_sw{};
      std::vector<RexCandidateButton> hud_sw_cands;
      rex_monitor::GetScreenWatcherState(hud_sw, hud_sw_cands);

      char hl_buf[24], tgt_buf[24], rgb_buf[24];
      if (hud_sw.has_highlight) snprintf(hl_buf, sizeof(hl_buf), "%.2f,%.2f", hud_sw.hl_u, hud_sw.hl_v);
      else snprintf(hl_buf, sizeof(hl_buf), "-1.00,-1.00");
      if (hud_sw.has_target) snprintf(tgt_buf, sizeof(tgt_buf), "%.2f,%.2f", hud_sw.target_u, hud_sw.target_v);
      else snprintf(tgt_buf, sizeof(tgt_buf), "-1.00,-1.00");
      if (hud_sw.has_cursor_rgb) snprintf(rgb_buf, sizeof(rgb_buf), "%u,%u,%u", hud_sw.cursor_r, hud_sw.cursor_g, hud_sw.cursor_b);
      else snprintf(rgb_buf, sizeof(rgb_buf), "---,---,---");

      const char* boot_stage_name = rex::GetBootStageName(boot_tel.boot_stage);
      const bool hang_active = g_guest_hang_detected.load(std::memory_order_acquire);
      const bool hang_is_gpu_stall = g_hang_is_gpu_stall.load(std::memory_order_acquire);
      char hang_hud_buf[96]{};
      if (hang_active) {
        std::lock_guard<std::mutex> lock(g_hang_hud_mutex);
        std::snprintf(hang_hud_buf, sizeof(hang_hud_buf), "%s", g_hang_hud_state);
      }
      auto draw_fault_lines = [&](bool compact) {
        if (boot_tel.fault_signal == 0 && boot_tel.fault_addr == 0) return;
#if REX_PLATFORM_IOS
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.4f);
        ImGui::PushTextWrapPos((std::max)(360.0f, io.DisplaySize.x - 44.0f));
#endif
        if (compact) {
          ImGui::Text("Fault: Sig=%u @ 0x%llX Thr=%s GPC=0x%08X GLR=0x%08X",
                      boot_tel.fault_signal,
                      static_cast<unsigned long long>(boot_tel.fault_addr),
                      boot_tel.fault_thread[0] ? boot_tel.fault_thread : "-",
                      boot_tel.fault_guest_pc,
                      boot_tel.fault_guest_lr);
        } else {
          ImGui::Text("Fault:     Sig=%u FaultAddr=0x%llX Thr=%s GPC=0x%08X GLR=0x%08X",
                      boot_tel.fault_signal,
                      static_cast<unsigned long long>(boot_tel.fault_addr),
                      boot_tel.fault_thread[0] ? boot_tel.fault_thread : "-",
                      boot_tel.fault_guest_pc,
                      boot_tel.fault_guest_lr);
        }
#if REX_PLATFORM_IOS
        ImGui::Text("FaultHost: PC=0x%llX LR=0x%llX Insn=0x%08X",
                    static_cast<unsigned long long>(boot_tel.fault_host_pc),
                    static_cast<unsigned long long>(boot_tel.fault_host_lr),
                    boot_tel.fault_insn);
        ImGui::Text("Sym=%s", crash_sym);
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
#else
        ImGui::Text("FaultHost: PC=0x%llX LR=0x%llX Insn=0x%08X Sym=%s",
                    static_cast<unsigned long long>(boot_tel.fault_host_pc),
                    static_cast<unsigned long long>(boot_tel.fault_host_lr),
                    boot_tel.fault_insn,
                    crash_sym);
#endif
      };

      auto draw_perf_line = [&](bool minimal) {
#if REX_PLATFORM_IOS
        (void)minimal;
        const RexIosPerfSnapshot ios_perf = rex_ios_get_perf_snapshot();
        const bool native = rex::ui::Presenter::IsBypassXenosPm4();
        const auto nt = rex::ui::Presenter::GetNativeRendererTelemetry();
        ImGui::Text("ms Guest %.1f | Rec %.1f | Tex %.1f | GPU %.1f | XenosBypass=%s",
                    ios_perf.cpu_ms, native ? nt.native_cpu_ms : ios_perf.enc_ms,
                    native ? peggle2::native_renderer::TextureCpuMs() : ios_perf.tex_ms,
                    ios_perf.gpu_ms, native ? "ON" : "OFF");
        ImGui::Text("%s%s%u Hz  %u draws  %.2fx  %s", rex_ios_power_tag(),
                    g_opt_low_power_scale.load() && rex_ios_power_tag()[0] ? " AUTO " : " ",
                    GetActiveTargetFps(), ios_perf.draws_per_frame, ren_scale,
                    rex_ios_get_thermal_state_name());
#else
        const auto gfb = rex::ui::Presenter::GetGuestFrameBreakdown();
        const char* api_name = GetActiveGraphicsApiName();
        ImGui::Text(minimal ? "Perf: CPU=%.2f GPU=%.2f Draws=%u API=%s EDRAM=%s"
                            : "Perf:     CPU=%.2f GPU=%.2f Draws=%u API=%s EDRAM=%s",
                    gfb.active_work_ms, gfb.gpu_hw_ms, gfb.draw_calls_per_frame,
                    api_name, rex::ui::Presenter::GetActiveEdramPathName());
#endif
      };

      if (hud_mode == kHudVisible) {
        ImGui::Text("[ReXGlue Telemetry | RT=%s]", rex::GetRuntimeBuildTag());
        ImGui::Text("BootStage: %d:%s (0:Init|1:ArenaOK|2:XexOK|3:VFS(%u files)|4:ThreadRun|5:VdSwap) Base=0x%llX%s%s",
                    boot_tel.boot_stage, boot_stage_name, boot_tel.bundle_assets,
                    static_cast<unsigned long long>(boot_tel.guest_base),
                    boot_tel.boot_error[0] ? " Err=" : "",
                    boot_tel.boot_error[0] ? boot_tel.boot_error : "");
        const char* cpu_state_name = rex::GetGuestThreadStateName(boot_tel.guest_state);
        ImGui::Text("GuestCPU:  Ticks=%llu | PC=0x%08X | LR=0x%08X | State=%s%s | VBlanks=%llu",
                    static_cast<unsigned long long>(boot_tel.guest_ticks),
                    boot_tel.guest_pc,
                    boot_tel.guest_lr,
                    cpu_state_name,
                    boot_tel.gpu_fence_wait ? "+GPUWait" : "",
                    static_cast<unsigned long long>(boot_tel.vblanks));
        draw_fault_lines(false);
        if (hang_active) {
          ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f),
                             hang_is_gpu_stall ? "GPU STALL: %s (see peggle2_hang.log)"
                                               : "HANG:      %s (see peggle2_hang.log)",
                             hang_hud_buf[0] ? hang_hud_buf : "stalled");
        }
        ImGui::Text("GuestGPU:  PM4Packets=%llu | Draws=%llu | Shaders=%llu | VdSwaps=%llu",
                    static_cast<unsigned long long>(boot_tel.pm4_packets),
                    static_cast<unsigned long long>(boot_tel.guest_draws),
                    static_cast<unsigned long long>(boot_tel.shaders_compiled),
                    static_cast<unsigned long long>(boot_tel.vd_swaps));
        draw_perf_line(false);
        ImGui::Text("VFS:       OK=%u | Fail=%u | Last=%s",
                    boot_tel.vfs_opens_ok, boot_tel.vfs_opens_fail,
                    boot_tel.last_fail[0] ? boot_tel.last_fail : "None");
        if (hud_in_gp) {
          ImGui::Text("Aim [F2]: %s | Menu [F3]: %s | Screen: GAMEPLAY (gun=0x%08X %.1f deg)",
                      AimModeName(aim_mode_hud), MenuModeName(menu_mode_hud),
                      rex_monitor::GetLastTurretPtr(), rex_monitor::GetLastTurretAngleDeg());
        } else {
          ImGui::Text("Aim [F2]: %s | Menu [F3]: %s | Screen: %s (Cand=%zu)",
                      AimModeName(aim_mode_hud), MenuModeName(menu_mode_hud),
                      hud_sw.screen_name[0] ? hud_sw.screen_name : "UNKNOWN",
                      hud_sw_cands.size());
        }
        ImGui::Text("ScreenWatcher [0.1s]: Motion=%.1f%% | CursorRGB=(%s) | Highlight=(%s) -> MouseBtn=(%s)",
                    hud_sw.motion_pct, rgb_buf, hl_buf, tgt_buf);
        ImGui::Text("Framerate Mode: %s", kFpsPresets[fps_idx].name);
        ImGui::Text("Host Present:   %.1f FPS (%.2f ms | p99=%.2f max=%.2f)",
                    host_fps, host_ms,
                    g_telemetry_host_p99_ms.load(std::memory_order_relaxed),
                    g_telemetry_host_max_ms.load(std::memory_order_relaxed));
        ImGui::Text("Rendered FPS:   %.1f (%.2f ms)", ren_fps, ren_ms);
        const bool guest_stalled = (hang_active && !hang_is_gpu_stall) || sim_fps <= 0.1f;
        const bool guest_ok = !guest_stalled && (sim_fps >= 57.0f && sim_fps <= 63.0f);
        const ImVec4 guest_col = guest_stalled
                                     ? ImVec4(1.0f, 0.25f, 0.25f, 1.0f)
                                     : (guest_ok ? ImVec4(0.2f, 1.0f, 0.2f, 1.0f)
                                                 : ImVec4(1.0f, 0.9f, 0.2f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, guest_col);
        ImGui::Text("Guest Logic:    %.1f FPS (%.2fx speed)", sim_fps, speed);
        ImGui::PopStyleColor();
#if !REX_PLATFORM_IOS
        const char* ren_name = (nt_hud.active && nt_hud.bypass_effective) ? "Native" : "Xenos";
        ImGui::Text("Rates: Renderer=%s [F5] Hook=%u VdSwap=%u GpuSwap=%u Present=%u Build=%s",
                    ren_name,
                    g_rate_hook_hz.load(std::memory_order_relaxed),
                    g_rate_vdswap_hz.load(std::memory_order_relaxed),
                    g_rate_gpuswap_hz.load(std::memory_order_relaxed),
                    g_rate_present_hz.load(std::memory_order_relaxed),
                    GetAppBuildSha());
        show_stages();
        if (nt_hud.active && nt_hud.bypass_effective) {
          ImGui::Text("Gpu:   Native(%s) Draws=%u %.2fms | Xenos Early=%llu Lost=%d",
                      nt_hud.driver_name[0] ? nt_hud.driver_name : "sdl_gpu",
                      nt_hud.total_draws, nt_hud.native_frame_ms,
                      static_cast<unsigned long long>(g_gpu_early_returns.load(std::memory_order_relaxed)),
                      g_gpu_device_lost.load(std::memory_order_relaxed));
        } else {
          ImGui::Text("Gpu:   Draws=%u Res=%u Early=%llu Tmo=%llu Lost=%d",
                      g_rate_gpu_draws_hz.load(std::memory_order_relaxed),
                      g_rate_gpu_resolves_hz.load(std::memory_order_relaxed),
                      static_cast<unsigned long long>(g_gpu_early_returns.load(std::memory_order_relaxed)),
                      static_cast<unsigned long long>(g_gpu_fence_timeouts.load(std::memory_order_relaxed)),
                      g_gpu_device_lost.load(std::memory_order_relaxed));
        }
#endif
        ImGui::Text("Render Res:     %ux%u (%.2fx)", ren_w, ren_h, ren_scale);
        ImGui::Text("VSync:          %s", vsync_idx == kVSyncOff ? "Off (Host Pacer)" : "On (Swapchain)");
        ImGui::Text("FPS Limiter:    %s", is_uncapped ? "Uncapped Present" : "Match Target Hz");
        int tex_idx = g_opt_tex.load(std::memory_order_relaxed);
#if !REX_PLATFORM_IOS
        const int sharp_idx = std::clamp(g_opt_fsr_sharp.load(std::memory_order_relaxed), 0, kFsrSharpCount - 1);
        if (tex_idx == kTexFsr) {
          ImGui::Text("Display:        API=%s | Scale=%.2fx | Filter=%s (Sharp=%.2f)",
                      GetActiveGraphicsApiName(), ren_scale, GetTexFilterName(tex_idx),
                      kFsrSharpPresets[sharp_idx].reduction);
        } else {
          ImGui::Text("Display:        API=%s | Scale=%.2fx | Filter=%s",
                      GetActiveGraphicsApiName(), ren_scale, GetTexFilterName(tex_idx));
        }
#else
        ImGui::Text("Texture Filter: %s", GetTexFilterName(tex_idx));
#endif
        uint32_t active_v = rex::ui::Presenter::active_audio_voice_count();
        uint32_t sub_f = rex::ui::Presenter::submitted_audio_frame_count();
        ImGui::Text("Audio:          XMA=%u/320 Frames=%u", active_v, sub_f);
        const char* active_target =
            (!hud_in_gp && hud_sw.has_target && hud_sw.target_name[0])
                ? hud_sw.target_name
                : (hud_hov ? hud_hov : "None");
        ImGui::Text("Input:          Stick=%-6d Buttons=0x%04X | Target: %s",
                    (int)g_telemetry_stick_lx.load(std::memory_order_relaxed),
                    (unsigned int)g_telemetry_buttons.load(std::memory_order_relaxed),
                    active_target);
        if (g_rec_active.load(std::memory_order_relaxed)) {
          ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "REC:            tick %llu",
                             static_cast<unsigned long long>(g_rec_tick.load(std::memory_order_relaxed)));
        } else if (g_play_active.load(std::memory_order_relaxed)) {
          ImGui::TextColored(ImVec4(0.3f, 0.9f, 1.0f, 1.0f), "PLAY:           tick %llu / %llu",
                             static_cast<unsigned long long>(g_play_tick.load(std::memory_order_relaxed)),
                             static_cast<unsigned long long>(g_play_end_tick.load(std::memory_order_relaxed)));
        }
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.85f, 0.85f, 1.0f));
        ImGui::Text("[F1] Settings | [F6] %s | [F7] %s | [F9] Dump Diag",
                    g_rec_active.load(std::memory_order_relaxed) ? "Stop Rec" : "Rec",
                    g_play_active.load(std::memory_order_relaxed) ? "Stop Play" : "Play");
        ImGui::PopStyleColor();
        {
          const int64_t flash_until = g_manual_dump_flash_until_ms.load(std::memory_order_relaxed);
          const int64_t now_hud_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                         std::chrono::steady_clock::now().time_since_epoch())
                                         .count();
          if (now_hud_ms < flash_until) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                               "[F9] Diagnostic saved to peggle2_hang.log");
          }
        }
      } else if (hud_mode == kHudMinimal) {
        const char* rec_tag = g_rec_active.load(std::memory_order_relaxed) ? " [REC]" :
                              (g_play_active.load(std::memory_order_relaxed) ? " [PLAY]" : "");
        const char* min_cpu_state = rex::GetGuestThreadStateName(boot_tel.guest_state);
        ImGui::Text("BootStage: %d:%s (VFS=%u) RT=%s | GuestCPU: Ticks=%llu PC=0x%08X LR=0x%08X %s%s VBlanks=%llu",
                    boot_tel.boot_stage, boot_stage_name, boot_tel.bundle_assets,
                    rex::GetRuntimeBuildTag(),
                    static_cast<unsigned long long>(boot_tel.guest_ticks),
                    boot_tel.guest_pc,
                    boot_tel.guest_lr,
                    min_cpu_state,
                    boot_tel.gpu_fence_wait ? "+GPUWait" : "",
                    static_cast<unsigned long long>(boot_tel.vblanks));
        draw_fault_lines(true);
        if (hang_active) {
          ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f),
                             hang_is_gpu_stall ? "GPU STALL: %s" : "HANG: %s",
                             hang_hud_buf[0] ? hang_hud_buf : "stalled");
        }
        ImGui::Text("GuestGPU: PM4=%llu Draws=%llu Shaders=%llu VdSwaps=%llu | VFS: OK=%u Fail=%u Last=%s",
                    static_cast<unsigned long long>(boot_tel.pm4_packets),
                    static_cast<unsigned long long>(boot_tel.guest_draws),
                    static_cast<unsigned long long>(boot_tel.shaders_compiled),
                    static_cast<unsigned long long>(boot_tel.vd_swaps),
                    boot_tel.vfs_opens_ok, boot_tel.vfs_opens_fail,
                    boot_tel.last_fail[0] ? boot_tel.last_fail : "None");
        ImGui::Text("Aim [F2]: %s | Menu [F3]: %s | %s Q=%u",
                    AimModeName(aim_mode_hud), MenuModeName(menu_mode_hud),
                    hud_in_gp ? "GAMEPLAY" : "MENUS", hud_gpu.quad_count);
        ImGui::Text("Host: %.1f FPS (%.1fms) | Ren: %.1f | Sim: %.1f (%.2fx) | %ux%u | Stick=%d%s | [F1] | [F9]",
                    host_fps, host_ms, ren_fps, sim_fps, speed,
                    ren_w, ren_h,
                    (int)g_telemetry_stick_lx.load(std::memory_order_relaxed), rec_tag);
        draw_perf_line(true);
#if !REX_PLATFORM_IOS
        const char* ren_name = (nt_hud.active && nt_hud.bypass_effective) ? "Native" : "Xenos";
        ImGui::Text("Rates: Renderer=%s [F5] Hook=%u VdSwap=%u GpuSwap=%u Present=%u Build=%s",
                    ren_name,
                    g_rate_hook_hz.load(std::memory_order_relaxed),
                    g_rate_vdswap_hz.load(std::memory_order_relaxed),
                    g_rate_gpuswap_hz.load(std::memory_order_relaxed),
                    g_rate_present_hz.load(std::memory_order_relaxed),
                    GetAppBuildSha());
        show_stages();
        if (nt_hud.active && nt_hud.bypass_effective) {
          ImGui::Text("Gpu:   Native(%s) Draws=%u %.2fms | Xenos Early=%llu Lost=%d",
                      nt_hud.driver_name[0] ? nt_hud.driver_name : "sdl_gpu",
                      nt_hud.total_draws, nt_hud.native_frame_ms,
                      static_cast<unsigned long long>(g_gpu_early_returns.load(std::memory_order_relaxed)),
                      g_gpu_device_lost.load(std::memory_order_relaxed));
        } else {
          ImGui::Text("Gpu:   Draws=%u Res=%u Early=%llu Tmo=%llu Lost=%d",
                      g_rate_gpu_draws_hz.load(std::memory_order_relaxed),
                      g_rate_gpu_resolves_hz.load(std::memory_order_relaxed),
                      static_cast<unsigned long long>(g_gpu_early_returns.load(std::memory_order_relaxed)),
                      static_cast<unsigned long long>(g_gpu_fence_timeouts.load(std::memory_order_relaxed)),
                      g_gpu_device_lost.load(std::memory_order_relaxed));
        }
#endif
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
  }

  void DrawCheatsBadgeOverlay(ImGuiIO& io) {
    char msg_buf[128] = {};
    const bool has_msg = peggle2::cheats::GetStatusMessage(msg_buf, sizeof(msg_buf));
    const bool active = peggle2::cheats::AnyCheatActive();
    if (!active && !has_msg) return;

    ViewportRect vp = Compute16x9Viewport(io.DisplaySize.x, io.DisplaySize.y);
    ImGui::SetNextWindowPos(
        ImVec2(vp.x + vp.w - 14.0f, (std::max)(14.0f, vp.y + 14.0f)),
        ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration |
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav |
                             ImGuiWindowFlags_NoInputs;
    ImGui::SetNextWindowBgAlpha(0.72f);
    if (ImGui::Begin("##CheatsHudBadge", nullptr, flags)) {
      if (active) {
        ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), "[CHEATS]");
      }
      if (has_msg) {
        ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "%s", msg_buf);
      }
    }
    ImGui::End();
  }

  void DrawSettingsMenu(ImGuiIO& io) {
    const bool is_mobile =
#if REX_PLATFORM_IOS
        true;
#else
        (g_opt_input_style.load(std::memory_order_relaxed) == kInputMobileTouch);
#endif
    ViewportRect vp = Compute16x9Viewport(io.DisplaySize.x, io.DisplaySize.y);
#if REX_PLATFORM_IOS
    RexIosSafeInsets safe = rex_ios_get_safe_insets();
#else
    struct { float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f; } safe;
#endif
    const float ui_scale = is_mobile ? std::clamp(io.DisplaySize.y / 720.0f, 1.0f, 1.85f) : 1.0f;
    if (is_mobile) {
      const float max_w = (std::max)(360.0f, (std::min)(680.0f * ui_scale, vp.w * 0.92f));
      const float max_h = (std::max)(260.0f, io.DisplaySize.y - safe.top - safe.bottom - 24.0f);
      ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 220.0f), ImVec2(max_w, max_h));
    } else {
      ImGui::SetNextWindowSize(ImVec2(620, 520), ImGuiCond_FirstUseEver);
    }
    ImGui::SetNextWindowPos(ImVec2(vp.x + vp.w * 0.5f, vp.y + vp.h * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowBgAlpha(0.92f);

    bool open = true;
    const ImGuiWindowFlags win_flags =
        ImGuiWindowFlags_NoCollapse |
        (is_mobile ? ImGuiWindowFlags_NoMove : ImGuiWindowFlags_AlwaysAutoResize);
    if (is_mobile) {
      ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * ui_scale);
    }
    const bool in_cheats_sub = g_cheats_submenu_open.load(std::memory_order_relaxed);
    if (ImGui::Begin("ReXGlue Settings (F1)", &open, win_flags)) {
      const float row_h = is_mobile ? (30.0f * ui_scale) : 0.0f;
      const float label_col_w = 215.0f * ui_scale;
      const float step_btn_w = is_mobile ? (40.0f * ui_scale) : 24.0f;
      const float val_col_w = 190.0f * ui_scale;

      if (in_cheats_sub) {
        ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), "Cheats (Beta)");
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.70f, 0.78f, 0.85f, 1.0f),
                           "- Reset OFF automatically on boot");
        ImGui::Separator();
        ImGui::Spacing();

        auto draw_cheat_option = [&](int index, const char* label, const char* value,
                                     bool active_tint, std::function<void(int)> on_change) {
          const bool is_selected =
              (g_selected_cheat_item.load(std::memory_order_relaxed) == index);
          if (is_selected) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.25f, 1.0f));
          } else if (active_tint) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 1.0f, 0.55f, 1.0f));
          }

          char row_id[64];
          snprintf(row_id, sizeof(row_id), "%s %-20s##cheat_row%d",
                   is_selected ? ">>" : "  ", label, index);
          if (ImGui::Selectable(row_id, is_selected, ImGuiSelectableFlags_AllowOverlap,
                                ImVec2(label_col_w, row_h))) {
            g_selected_cheat_item.store(index, std::memory_order_relaxed);
            on_change(1);
          }
          ImGui::SameLine();

          char btn_l[16], btn_v[64], btn_r[16];
          snprintf(btn_l, sizeof(btn_l), "<##copt%d", index);
          snprintf(btn_v, sizeof(btn_v), "%s##cval%d", value, index);
          snprintf(btn_r, sizeof(btn_r), ">##copt%d", index);

          if (ImGui::Button(btn_l, ImVec2(step_btn_w, row_h))) {
            g_selected_cheat_item.store(index, std::memory_order_relaxed);
            on_change(-1);
          }
          ImGui::SameLine();
          if (is_mobile) {
            if (ImGui::Selectable(btn_v, false, 0, ImVec2(val_col_w, row_h))) {
              g_selected_cheat_item.store(index, std::memory_order_relaxed);
              on_change(1);
            }
          } else {
            ImGui::Text(" %-22s ", value);
          }
          ImGui::SameLine();
          if (ImGui::Button(btn_r, ImVec2(step_btn_w, row_h))) {
            g_selected_cheat_item.store(index, std::memory_order_relaxed);
            on_change(1);
          }

          if (is_selected || active_tint) {
            ImGui::PopStyleColor();
          }
        };

        auto draw_cheat_action = [&](int index, const char* label, const char* btn_label,
                                     const ImVec4& accent, std::function<void()> on_trigger) {
          const bool is_selected =
              (g_selected_cheat_item.load(std::memory_order_relaxed) == index);
          if (is_selected) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.25f, 1.0f));
          } else {
            ImGui::PushStyleColor(ImGuiCol_Text, accent);
          }
          char row_id[64];
          snprintf(row_id, sizeof(row_id), "%s %-28s##cheat_act%d",
                   is_selected ? ">>" : "  ", label, index);
          if (ImGui::Selectable(row_id, is_selected, ImGuiSelectableFlags_AllowOverlap,
                                ImVec2(label_col_w + step_btn_w + 16.0f, row_h))) {
            g_selected_cheat_item.store(index, std::memory_order_relaxed);
            on_trigger();
          }
          ImGui::PopStyleColor();
          ImGui::SameLine();
          char btn_id[48];
          snprintf(btn_id, sizeof(btn_id), "%s##cbtn%d", btn_label, index);
          if (ImGui::Button(btn_id, ImVec2(val_col_w, row_h))) {
            g_selected_cheat_item.store(index, std::memory_order_relaxed);
            on_trigger();
          }
        };

        const bool inf_balls =
            peggle2::cheats::g_cheat_infinite_balls.load(std::memory_order_relaxed);
        draw_cheat_option(0, "Infinite Balls:", inf_balls ? "ON" : "OFF", inf_balls,
                          [](int dir) { StepCheatItem(0, dir); });

        const bool all_pu =
            peggle2::cheats::g_cheat_all_powerups.load(std::memory_order_relaxed);
        draw_cheat_option(1, "All Power-Up Balls:", all_pu ? "ON" : "OFF", all_pu,
                          [](int dir) { StepCheatItem(1, dir); });

        const int peg_mode =
            peggle2::cheats::g_cheat_peg_color.load(std::memory_order_relaxed);
        draw_cheat_option(2, "Peg Colors:", peggle2::cheats::PegColorModeName(peg_mode),
                          peg_mode != peggle2::cheats::kPegColorOff,
                          [](int dir) { StepCheatItem(2, dir); });

        ImGui::Spacing();
        draw_cheat_action(3, "Beat Level Instantly", "Trigger [Enter / A / Tap]",
                          ImVec4(1.0f, 0.85f, 0.35f, 1.0f),
                          []() { StepCheatItem(3, 1); });
        draw_cheat_action(4, "Reset All Cheats", "Reset",
                          ImVec4(0.95f, 0.55f, 0.55f, 1.0f),
                          []() { StepCheatItem(4, 1); });
        draw_cheat_action(5, "< Back to Settings", "Back [Esc / B]",
                          ImVec4(0.70f, 0.85f, 1.0f, 1.0f),
                          []() { StepCheatItem(5, 1); });

        char msg_buf[128] = {};
        if (peggle2::cheats::GetStatusMessage(msg_buf, sizeof(msg_buf))) {
          ImGui::Spacing();
          ImGui::TextColored(ImVec4(0.45f, 0.95f, 0.55f, 1.0f), "%s", msg_buf);
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        if (ImGui::Button("Close (F1)", ImVec2(0.0f, row_h))) {
          open = false;
        }
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.65f, 0.90f, 0.65f, 1.0f), "(Session-only, never saved)");
        ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f),
                           is_mobile ? "Tap row or < / > to toggle/trigger  |  Tap Close to resume"
                                     : "Nav: [Up/Down] Select  |  [Left/Right/Enter] Toggle/Trigger  |  [Esc] Back");
      } else {
        ImGui::TextColored(ImVec4(0.4f, 0.85f, 1.0f, 1.0f), "Performance & Simulation Cadence");
        ImGui::Separator();
        ImGui::Spacing();

        auto draw_option = [&](int index, const char* label, const char* value,
                               std::function<void(int)> on_change) {
        bool is_selected = (g_selected_menu_item.load(std::memory_order_relaxed) == index);
        if (is_selected) {
          ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.25f, 1.0f)); // Bright yellow
        }

        char row_id[64];
        snprintf(row_id, sizeof(row_id), "%s %-20s##row%d", is_selected ? ">>" : "  ", label, index);
        if (ImGui::Selectable(row_id, is_selected, ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(label_col_w, row_h))) {
          g_selected_menu_item.store(index, std::memory_order_relaxed);
          on_change(1);
          SaveUserSettings();
        }
        ImGui::SameLine();

        char btn_l[16], btn_v[64], btn_r[16];
        snprintf(btn_l, sizeof(btn_l), "<##opt%d", index);
        snprintf(btn_v, sizeof(btn_v), "%s##val%d", value, index);
        snprintf(btn_r, sizeof(btn_r), ">##opt%d", index);

        if (ImGui::Button(btn_l, ImVec2(step_btn_w, row_h))) {
          g_selected_menu_item.store(index, std::memory_order_relaxed);
          on_change(-1);
          SaveUserSettings();
        }
        ImGui::SameLine();
        if (is_mobile) {
          if (ImGui::Selectable(btn_v, false, 0, ImVec2(val_col_w, row_h))) {
            g_selected_menu_item.store(index, std::memory_order_relaxed);
            on_change(1);
            SaveUserSettings();
          }
        } else {
          ImGui::Text(" %-22s ", value);
        }
        ImGui::SameLine();
        if (ImGui::Button(btn_r, ImVec2(step_btn_w, row_h))) {
          g_selected_menu_item.store(index, std::memory_order_relaxed);
          on_change(1);
          SaveUserSettings();
        }

        if (is_selected) {
          ImGui::PopStyleColor();
        }
      };

      // 1. Target FPS / Hz
      int fps_idx = g_target_fps_index.load(std::memory_order_relaxed);
      draw_option(0, "Target FPS / Hz:", kFpsPresets[fps_idx].name, [](int dir) {
        int cur = g_target_fps_index.load(std::memory_order_relaxed);
        g_target_fps_index.store(StepFpsPresetIndex(cur, dir), std::memory_order_relaxed);
      });

      // 2. VSync
      int vsync_idx = g_opt_vsync.load(std::memory_order_relaxed);
      const char* vsync_names[kVSyncCount] = { "Off (Host Pacer)", "On (Swapchain)" };
      draw_option(1, "VSync:", vsync_names[vsync_idx], [](int dir) {
        int cur = g_opt_vsync.load(std::memory_order_relaxed);
        g_opt_vsync.store((cur + dir + kVSyncCount) % kVSyncCount, std::memory_order_relaxed);
      });

      // 3. FPS Limiter Mode
#if REX_PLATFORM_IOS
      ImGui::Text("Display Link: %u Hz", GetActiveTargetFps());
#else
      int limiter_idx = g_opt_limiter.load(std::memory_order_relaxed);
      const char* limiter_names[kLimiterCount] = { "Match Target Hz", "Uncapped Present" };
      draw_option(2, "FPS Limiter Mode:", limiter_names[limiter_idx], [](int dir) {
        int cur = g_opt_limiter.load(std::memory_order_relaxed);
        g_opt_limiter.store((cur + dir + kLimiterCount) % kLimiterCount, std::memory_order_relaxed);
      });
#endif

      // 4. Resolution Scale
      int res_idx = g_opt_res.load(std::memory_order_relaxed);
      const char* res_names[kResCount] = {
        "0.25x (180p)", "0.5x (360p)", "0.75x (540p)", "1.0x (720p)",
        "1.5x (1080p)", "2.0x (1440p)", "3.0x (4K)"
#if !REX_PLATFORM_IOS
        , "Window-Matched"
#endif
      };
      draw_option(3, "Resolution Scale:", res_names[res_idx], [](int dir) {
        int cur = g_opt_res.load(std::memory_order_relaxed);
        g_opt_res.store((cur + dir + kResCount) % kResCount, std::memory_order_relaxed);
      });

      // 5. Texture Filtering / Upscale
      int tex_idx = g_opt_tex.load(std::memory_order_relaxed);
      draw_option(4, "Upscaler / Filter:", GetTexFilterName(tex_idx), [](int dir) {
        int cur = g_opt_tex.load(std::memory_order_relaxed);
        int next = (cur + dir + kTexCount) % kTexCount;
        g_opt_tex.store(next, std::memory_order_relaxed);
#if !REX_PLATFORM_IOS
        ApplyTexFilterSetting(next, true);
#endif
      });

      // 6. Telemetry HUD
      int hud_idx = g_opt_hud.load(std::memory_order_relaxed);
      const char* hud_names[kHudCount] = { "Visible", "Minimal", "Hidden" };
      draw_option(5, "Telemetry HUD:", hud_names[hud_idx], [](int dir) {
        int cur = g_opt_hud.load(std::memory_order_relaxed);
        g_opt_hud.store((cur + dir + kHudCount) % kHudCount, std::memory_order_relaxed);
      });

      // 7. Audio Buffer Sync
      int audio_idx = g_opt_audio.load(std::memory_order_relaxed);
      const char* audio_names[kAudioCount] = { "Normal", "Safe" };
      draw_option(6, "Audio Buffer Sync:", audio_names[audio_idx], [](int dir) {
        int cur = g_opt_audio.load(std::memory_order_relaxed);
        g_opt_audio.store((cur + dir + kAudioCount) % kAudioCount, std::memory_order_relaxed);
      });

      // 8. Input Style
      int style_idx = g_opt_input_style.load(std::memory_order_relaxed);
      const char* style_names[kInputStyleCount] = {
        "PC Mouse (Hover + Click)", "Mobile Touch Sim (Drag Aim)", "Controller Only"
      };
      draw_option(7, "Input Style:", style_names[style_idx], [](int dir) {
        int cur = g_opt_input_style.load(std::memory_order_relaxed);
        g_opt_input_style.store((cur + dir + kInputStyleCount) % kInputStyleCount, std::memory_order_relaxed);
      });

      // 9. Show UI Colliders
      int col_idx = g_opt_ui_colliders.load(std::memory_order_relaxed);
      const char* col_names[kCollidersCount] = { "Off", "On (Debug Wireframe)" };
      draw_option(8, "Show UI Colliders:", col_names[col_idx], [](int dir) {
        int cur = g_opt_ui_colliders.load(std::memory_order_relaxed);
        g_opt_ui_colliders.store((cur + dir + kCollidersCount) % kCollidersCount, std::memory_order_relaxed);
      });

      // 10. Gameplay Aim Mode [F2]
      int aim_mode_idx = g_opt_mouse_aim.load(std::memory_order_relaxed);
      draw_option(9, "Gameplay Aim [F2]:", AimModeName(aim_mode_idx), [](int dir) {
        int cur = g_opt_mouse_aim.load(std::memory_order_relaxed);
        g_opt_mouse_aim.store((cur + dir + kAimModeCount) % kAimModeCount, std::memory_order_relaxed);
      });

      // 11. Menu Hitbox Mode [F3]
      int menu_mode_idx = g_opt_menu_mode.load(std::memory_order_relaxed);
      draw_option(10, "Menu Hitbox [F3]:", MenuModeName(menu_mode_idx), [](int dir) {
        int cur = g_opt_menu_mode.load(std::memory_order_relaxed);
        g_opt_menu_mode.store((cur + dir + kMenuModeCount) % kMenuModeCount, std::memory_order_relaxed);
      });

      // 12. Mouse Sensitivity
      int sens_idx = g_opt_sens.load(std::memory_order_relaxed);
      const char* sens_names[kSensCount] = { "Low", "Medium", "High", "Very High" };
      draw_option(11, "Mouse Sensitivity:", sens_names[sens_idx], [](int dir) {
        int cur = g_opt_sens.load(std::memory_order_relaxed);
        g_opt_sens.store((cur + dir + kSensCount) % kSensCount, std::memory_order_relaxed);
      });

      // 13. Mouse Button Swap
      int swap_idx = g_opt_mouse_swap.load(std::memory_order_relaxed);
#ifdef _WIN32
      bool win_swapped_now = (GetSystemMetrics(SM_SWAPBUTTON) != 0);
#else
      bool win_swapped_now = false;
#endif
      char swap_auto_label[64];
      snprintf(swap_auto_label, sizeof(swap_auto_label), "Auto (%s)", win_swapped_now ? "Swapped" : "Normal");
      const char* swap_names[kSwapCount] = { swap_auto_label, "Normal", "Swapped" };
      draw_option(12, "Mouse Button Swap:", swap_names[swap_idx], [](int dir) {
        int cur = g_opt_mouse_swap.load(std::memory_order_relaxed);
        g_opt_mouse_swap.store((cur + dir + kSwapCount) % kSwapCount, std::memory_order_relaxed);
      });

      // 14. On-Screen Touch Buttons (A / B / Start)
      int tb_idx = g_opt_touch_controls.load(std::memory_order_relaxed);
      const char* tb_names[kTouchControlsCount] = { "Show", "Hide" };
      draw_option(13, "Touch Buttons:", tb_names[tb_idx], [](int dir) {
        int cur = g_opt_touch_controls.load(std::memory_order_relaxed);
        g_opt_touch_controls.store((cur + dir + kTouchControlsCount) % kTouchControlsCount,
                                   std::memory_order_relaxed);
      });
#if REX_PLATFORM_IOS
      // 15. Automatic 0.75x Render Resolution in Low Power Mode / Thermal Throttle
      int lp_idx = g_opt_low_power_scale.load(std::memory_order_relaxed);
      const char* lp_names[2] = { "Off (Target Hz)", "On (Auto 30Hz / 0.75x)" };
      draw_option(14, "Low Power & Thm:", lp_names[lp_idx ? 1 : 0], [](int dir) {
        (void)dir;
        int cur = g_opt_low_power_scale.load(std::memory_order_relaxed);
        g_opt_low_power_scale.store(cur ? 0 : 1, std::memory_order_relaxed);
      });
#else
      // 15. EDRAM Path (Auto defaults to RTV/FBO on Integrated GPUs)
      int edram_idx = g_opt_edram_mode.load(std::memory_order_relaxed);
      char edram_auto_label[48];
      snprintf(edram_auto_label, sizeof(edram_auto_label), "Auto (RTV on iGPU [%s])",
               rex::ui::Presenter::GetActiveEdramPathName());
      const char* edram_names[kEdramCount] = { edram_auto_label, "RTV / FBO", "ROV / FSI" };
      draw_option(14, "EDRAM Mode:", edram_names[edram_idx], [](int dir) {
        int cur = g_opt_edram_mode.load(std::memory_order_relaxed);
        int next = (cur + dir + kEdramCount) % kEdramCount;
        g_opt_edram_mode.store(next, std::memory_order_relaxed);
        ApplyEdramModeSetting(next, true);
      });

      // 16. Graphics API Backend (Restart Required when changed)
      int api_idx = g_opt_graphics_api.load(std::memory_order_relaxed);
      const char* active_api = GetActiveGraphicsApiName();
      const bool active_is_vk = (std::strcmp(active_api, "Vulkan") == 0);
      const bool matches_running = (api_idx == kApiVulkan) == active_is_vk;
      char api_label[48];
      snprintf(api_label, sizeof(api_label), "%s%s",
               (api_idx == kApiVulkan) ? "Vulkan" : "D3D12",
               matches_running ? " (Active)" : " (Restart Required)");
      draw_option(15, "Graphics API:", api_label, [](int dir) {
        int cur = g_opt_graphics_api.load(std::memory_order_relaxed);
        int next = (cur + dir + kApiCount) % kApiCount;
        g_opt_graphics_api.store(next, std::memory_order_relaxed);
        ApplyGraphicsApiSetting(next, true);
      });

      // 17. AMD FSR 1.0 Sharpness (RCAS Attenuation Stops, live)
      int sharp_idx = std::clamp(g_opt_fsr_sharp.load(std::memory_order_relaxed), 0, kFsrSharpCount - 1);
      draw_option(16, "FSR Sharpness:", kFsrSharpPresets[sharp_idx].label, [](int dir) {
        int cur = g_opt_fsr_sharp.load(std::memory_order_relaxed);
        int next = (cur + dir + kFsrSharpCount) % kFsrSharpCount;
        g_opt_fsr_sharp.store(next, std::memory_order_relaxed);
        ApplyFsrSharpnessSetting(next, true);
      });
#endif

      // 18. Renderer Backend (live F5 toggle: Native SDL_GPU vs Emulated Xenos)
      {
        const int ren_idx = g_opt_renderer.load(std::memory_order_relaxed);
#if REX_PLATFORM_IOS
        const char* ren_label = ren_idx == peggle2::native_renderer::kRendererNative
            ? (peggle2::native_renderer::IsNativeRendererActive() ? "Native (Metal)" : "Xenos (Fallback)")
            : "Emulated Xenos";
#else
        const auto nt_menu = rex::ui::Presenter::GetNativeRendererTelemetry();
        const char* ren_label = (ren_idx == peggle2::native_renderer::kRendererNative)
            ? (nt_menu.bypass_effective ? "Native (SDL_GPU) [F5]"
                                        : "Native (Warmup/Fallback)")
            : "Emulated Xenos [F5]";
#endif
        draw_option(kMenuIdxRenderer, "Renderer:", ren_label, [](int dir) {
          (void)dir;
          int cur = g_opt_renderer.load(std::memory_order_relaxed);
          int next = (cur == peggle2::native_renderer::kRendererNative)
                         ? peggle2::native_renderer::kRendererXenos
                         : peggle2::native_renderer::kRendererNative;
          g_opt_renderer.store(next, std::memory_order_relaxed);
          ApplyRendererSetting(next, true);
        });
      }

      // Art Pack: live toggle between PS4 1080p HD (when installed) and Xbox 360 Original
      {
        const int art_idx = g_opt_art_pack.load(std::memory_order_relaxed);
        const bool hd_avail = peggle2::hd::GetHdTexturePack().IsAvailable();
        const char* art_label = (art_idx == 0)
            ? (hd_avail ? "PS4 1080p HD" : "PS4 1080p HD (Not Installed)")
            : "Xbox 360 Original";
        draw_option(kMenuIdxArtPack, "Art Pack:", art_label, [](int dir) {
          (void)dir;
          int cur = g_opt_art_pack.load(std::memory_order_relaxed);
          int next = cur ? 0 : 1;
          g_opt_art_pack.store(next, std::memory_order_relaxed);
          peggle2::hd::GetHdTexturePack().SetEnabled(next == 0);
        });
      }

      // Magical Masters VFS Overlay: Auto (ON) vs OFF (Vanilla 360), requires restart on change
      {
        const int mm_idx = g_opt_magical_masters.load(std::memory_order_relaxed);
        const bool mm_found = g_mm_overlay_found.load(std::memory_order_relaxed);
        const bool mm_running = peggle2::mm::IsModConfigured();
        const bool mm_matches = (mm_idx == 0) == mm_running;
        const char* mm_label = "OFF (Vanilla 360)";
        if (!mm_found) {
          mm_label = (mm_idx == 0) ? "Auto (Not Installed)" : "OFF (Not Installed)";
        } else if (mm_matches) {
          mm_label = (mm_idx == 0) ? "Auto (ON)" : "OFF (Vanilla 360)";
        } else {
          mm_label = (mm_idx == 0) ? "Auto (ON - Restart Req.)" : "OFF (Vanilla - Restart Req.)";
        }
        draw_option(kMenuIdxMagicalMasters, "Magical Masters:", mm_label, [](int dir) {
          (void)dir;
          int cur = g_opt_magical_masters.load(std::memory_order_relaxed);
          g_opt_magical_masters.store(cur ? 0 : 1, std::memory_order_relaxed);
        });
      }
    draw_option(kMenuItemCount - 1, "Power Mode:",
                g_power_mode.load() ? "Eco (40Hz + Low Power)" : "Balanced", [](int) {
      g_power_mode.store(1 - g_power_mode.load());
    });
    if (g_power_mode.load())
      ImGui::TextDisabled("Eco caps presentation at 40 Hz, skips duplicate work and reduces CPU spin.");

      // Installer / Import Action: launch fPKG GUI on desktop or Document Picker on iOS
      {
        const bool is_selected =
            (g_selected_menu_item.load(std::memory_order_relaxed) == kMenuIdxInstallMm);
#if REX_PLATFORM_IOS
        const char* action_title = "Import Magical Masters Pack...";
        const char* btn_text = "Import >##mm_setup";
#else
        const char* action_title = "Install / Setup Magical Masters...";
        const char* btn_text = "Setup >##mm_setup";
#endif
        if (is_selected) {
          ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.25f, 1.0f));
        } else {
          ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.55f, 0.90f, 1.0f, 1.0f));
        }
        char row_id[64];
        snprintf(row_id, sizeof(row_id), "%s %-28s##row%d",
                 is_selected ? ">>" : "  ", action_title, kMenuIdxInstallMm);
        if (ImGui::Selectable(row_id, is_selected, ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(label_col_w, row_h))) {
          g_selected_menu_item.store(kMenuIdxInstallMm, std::memory_order_relaxed);
          StepSettingItem(kMenuIdxInstallMm, 1);
        }
        ImGui::SameLine();
        if (ImGui::Button(btn_text, ImVec2(val_col_w + step_btn_w * 2.0f + 16.0f, row_h))) {
          g_selected_menu_item.store(kMenuIdxInstallMm, std::memory_order_relaxed);
          StepSettingItem(kMenuIdxInstallMm, 1);
        }
        ImGui::PopStyleColor();
        const std::string setup_status = GetMmInstallerStatus();
        if (!setup_status.empty()) {
          ImGui::TextColored(ImVec4(0.65f, 0.92f, 0.75f, 1.0f), "    %s", setup_status.c_str());
        }
      }

      // Submenu link: Cheats (Beta) >
      {
        const bool is_selected =
            (g_selected_menu_item.load(std::memory_order_relaxed) == kMenuIdxCheats);
        const bool cheats_on = peggle2::cheats::AnyCheatActive();
        if (is_selected) {
          ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 0.25f, 1.0f));
        } else {
          ImGui::PushStyleColor(ImGuiCol_Text,
                                cheats_on ? ImVec4(0.45f, 1.0f, 0.55f, 1.0f)
                                          : ImVec4(1.0f, 0.84f, 0.25f, 1.0f));
        }
        char row_id[64];
        snprintf(row_id, sizeof(row_id), "%s %-20s##row%d",
                 is_selected ? ">>" : "  ", "Cheats (Beta) >", kMenuIdxCheats);
        if (ImGui::Selectable(row_id, is_selected, ImGuiSelectableFlags_AllowOverlap,
                              ImVec2(label_col_w, row_h))) {
          g_selected_menu_item.store(kMenuIdxCheats, std::memory_order_relaxed);
          StepSettingItem(kMenuIdxCheats, 1);
        }
        ImGui::SameLine();
        if (ImGui::Button("Open >##cheats_open", ImVec2(val_col_w + step_btn_w * 2.0f + 16.0f, row_h))) {
          g_selected_menu_item.store(kMenuIdxCheats, std::memory_order_relaxed);
          StepSettingItem(kMenuIdxCheats, 1);
        }
        ImGui::PopStyleColor();
      }

      ImGui::Spacing();
      ImGui::Separator();
      ImGui::Spacing();
      const ImVec2 footer_btn_sz(0.0f, row_h);
      if (ImGui::Button("Reset Defaults", footer_btn_sz)) {
        ResetUserSettings();
      }
#if REX_PLATFORM_IOS
      ImGui::SameLine();
      if (ImGui::Button("Change Game Source", footer_btn_sz)) {
        g_menu_open.store(false, std::memory_order_relaxed);
        rex_ios_present_game_picker(true, [](const std::string& chosen_path) {
          if (chosen_path.empty()) return;
          const std::string docs = rex_ios_get_documents_dir();
          const std::filesystem::path cfg =
              !g_settings_ini_path.empty()
                  ? (g_settings_ini_path.parent_path() / "peggle2.toml")
                  : (docs.empty() ? std::filesystem::path("peggle2.toml")
                                  : (std::filesystem::path(docs) / "peggle2.toml"));
          SaveGameDataRootToToml(cfg, std::filesystem::path(chosen_path));
        });
      }
#elif defined(_WIN32)
      ImGui::SameLine();
      if (ImGui::Button("Change Game Source", footer_btn_sz)) {
        g_menu_open.store(false, std::memory_order_relaxed);
        g_locate_state.mid_session = true;
        g_locate_state.defaults.config_path =
            !g_active_config_path.empty() ? g_active_config_path : (GetExeDirectory() / "peggle2.toml");
        std::string cur = g_active_game_source.string();
        snprintf(g_locate_state.path_buf, sizeof(g_locate_state.path_buf), "%s", cur.c_str());
        g_locate_state.needs_validate = true;
        g_locate_state.active.store(true, std::memory_order_release);
      }
#endif
      ImGui::SameLine();
      if (ImGui::Button("Close (F1)", footer_btn_sz)) {
        open = false;
      }
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.65f, 0.90f, 0.65f, 1.0f), "(Auto-saved to peggle2_settings.ini)");
      ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f),
                         is_mobile ? "Tap row or < / > to adjust  |  Tap Close to resume"
                                   : "Nav: [Up/Down] Select  |  [Left/Right/Enter] Adjust  |  [F1/Esc] Close");
      }
    }
    ImGui::End();
    if (is_mobile) {
      ImGui::PopFont();
    }

    if (!open) {
      g_cheats_submenu_open.store(false, std::memory_order_relaxed);
      g_menu_open.store(false, std::memory_order_relaxed);
    }
  }

  void DrawMobileHudToggle(ImGuiIO& io) {
    const bool is_mobile =
#if REX_PLATFORM_IOS
        true;
#else
        (g_opt_input_style.load(std::memory_order_relaxed) == kInputMobileTouch);
#endif
    ViewportRect vp = Compute16x9Viewport(io.DisplaySize.x, io.DisplaySize.y);
    if (!is_mobile) {
      g_ios_corner_held_mask.store(0, std::memory_order_relaxed);
      g_ios_hud_toggle_rect.active.store(false, std::memory_order_relaxed);
      g_ios_corner_strip_rect.active.store(false, std::memory_order_relaxed);
      return;
    }

#if REX_PLATFORM_IOS
    RexIosSafeInsets safe = rex_ios_get_safe_insets();
#else
    struct { float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f; } safe;
#endif
    const float W = io.DisplaySize.x;
    const float H = io.DisplaySize.y;
    const float ui_scale = std::clamp(H / 720.0f, 0.90f, 1.85f);
    const float edge_pad = 10.0f * ui_scale;
    const float right_bar = (std::max)(0.0f, W - (vp.x + vp.w));
    const float btn_w = std::clamp(88.0f * ui_scale, 76.0f, 148.0f);
    const float win_pad_w = btn_w + 14.0f * ui_scale;
    const bool wide_pillarbox = (right_bar >= win_pad_w + 8.0f);

    float anchor_x = W - (std::max)(edge_pad, safe.right + 6.0f);
    float pivot_x = 1.0f;
    if (wide_pillarbox) {
      const float clamped_safe_r =
          (std::min)(safe.right, (std::max)(4.0f, right_bar - win_pad_w - 4.0f));
      const float bar_l = vp.x + vp.w + 4.0f;
      const float bar_r = W - clamped_safe_r;
      anchor_x = 0.5f * (bar_l + bar_r);
      pivot_x = 0.5f;
    }
    const float center_y = 0.5f * ((safe.top + edge_pad) + (H - safe.bottom - edge_pad));

    ImGuiWindowFlags btn_flags = ImGuiWindowFlags_NoDecoration |
                                 ImGuiWindowFlags_AlwaysAutoResize |
                                 ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing |
                                 ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoNav;
    const bool menu_open = g_menu_open.load(std::memory_order_relaxed);
    const bool show_game_btns =
        !menu_open && (g_opt_touch_controls.load(std::memory_order_relaxed) == kTouchControlsShow);
    const bool in_gameplay = rex_monitor::IsInGameplay() &&
                             (rex_monitor::GetCurrentScreenId() == SCREEN_GAMEPLAY);

    ImGui::SetNextWindowPos(ImVec2(anchor_x, center_y), ImGuiCond_Always, ImVec2(pivot_x, 0.5f));
    ImGui::SetNextWindowBgAlpha(wide_pillarbox ? 0.35f : 0.22f);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * ui_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f * ui_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * ui_scale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7.0f * ui_scale, 7.0f * ui_scale));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * ui_scale, 7.0f * ui_scale));

    uint16_t held_mask = 0;
    const float btn_alpha = wide_pillarbox ? 0.52f : 0.36f;
    if (ImGui::Begin("##MobileCornerStrip", nullptr, btn_flags)) {
      const float util_h = 34.0f * ui_scale;
      const float action_h = 46.0f * ui_scale;
      auto style_btn = [&](const char* lbl, const ImVec4& col, float h) -> bool {
        ImGui::PushStyleColor(ImGuiCol_Button, col);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, col);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                              ImVec4(col.x, col.y, col.z, (std::min)(1.0f, col.w + 0.28f)));
        bool clicked = ImGui::Button(lbl, ImVec2(btn_w, h));
        ImGui::PopStyleColor(3);
        return clicked;
      };
      if (style_btn(menu_open ? "Close F1" : "F1 Menu",
                    ImVec4(0.24f, 0.36f, 0.58f, btn_alpha), util_h)) {
        bool next = !menu_open;
        g_menu_open.store(next, std::memory_order_relaxed);
        if (!next) {
          g_cheats_submenu_open.store(false, std::memory_order_relaxed);
        }
      }
      if (style_btn("HUD", ImVec4(0.26f, 0.28f, 0.34f, btn_alpha), util_h * 0.90f)) {
        int cur = g_opt_hud.load(std::memory_order_relaxed);
        g_opt_hud.store((cur + 1) % kHudCount, std::memory_order_relaxed);
      }

      if (menu_open) {
        ImGui::Separator();
        if (style_btn("Up", ImVec4(0.28f, 0.32f, 0.42f, btn_alpha), util_h * 0.90f)) {
          StepActiveMenuSelection(-1);
        }
        if (style_btn("Down", ImVec4(0.28f, 0.32f, 0.42f, btn_alpha), util_h * 0.90f)) {
          StepActiveMenuSelection(1);
        }
        if (style_btn("- Value", ImVec4(0.22f, 0.48f, 0.48f, btn_alpha), util_h * 0.90f)) {
          StepActiveMenuItem(-1);
        }
        if (style_btn("+ Value", ImVec4(0.22f, 0.54f, 0.38f, btn_alpha), util_h * 0.90f)) {
          StepActiveMenuItem(1);
        }
        if (g_cheats_submenu_open.load(std::memory_order_relaxed)) {
          if (style_btn("Back", ImVec4(0.55f, 0.34f, 0.24f, btn_alpha), util_h * 0.90f)) {
            HandleMenuBack();
          }
        }
      } else if (show_game_btns) {
        ImGui::Separator();
        auto pad_btn = [&](const char* lbl, uint16_t gp_mask, const ImVec4& col) {
          if (style_btn(lbl, col, action_h)) {
            g_ios_corner_latch_mask.fetch_or(gp_mask, std::memory_order_acq_rel);
          }
          if (ImGui::IsItemActive()) {
            held_mask |= gp_mask;
          }
        };
        pad_btn(in_gameplay ? "FIRE (A)" : "A", 0x1000, ImVec4(0.16f, 0.65f, 0.30f, btn_alpha));
        pad_btn("B", 0x2000, ImVec4(0.72f, 0.22f, 0.22f, btn_alpha));
        pad_btn("Start", 0x0010, ImVec4(0.22f, 0.36f, 0.68f, btn_alpha));
      }

      ImVec2 p = ImGui::GetWindowPos();
      ImVec2 s = ImGui::GetWindowSize();
      g_ios_hud_toggle_rect.active.store(false, std::memory_order_relaxed);
      UpdateMobileExcludeRect(g_ios_corner_strip_rect, true, p.x, p.y, p.x + s.x, p.y + s.y,
                              vp.x, vp.y, vp.w, vp.h);
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopFont();
    g_ios_corner_held_mask.store(show_game_btns ? held_mask : 0, std::memory_order_relaxed);
  }
};

void Peggle2App::OnPreSetup(rex::RuntimeConfig& config) {
  rex_monitor::Init();

  // Discover non-destructive Magical Masters overlay & 1080p HD art pack directories.
  std::vector<std::filesystem::path> asset_roots;
  auto push_root = [&](const std::filesystem::path& p) {
    if (p.empty()) return;
    std::error_code ec;
    std::filesystem::path norm = std::filesystem::weakly_canonical(p, ec);
    if (ec || norm.empty()) norm = p;
    for (const auto& existing : asset_roots) {
      if (existing == norm) return;
    }
    asset_roots.push_back(std::move(norm));
  };
  std::filesystem::path game_src = g_active_game_source;
  if (game_src.empty()) game_src = g_configured_game_root;
  if (!game_src.empty()) {
    std::error_code ec;
    if (std::filesystem::is_directory(game_src, ec)) {
      push_root(game_src);
      push_root(game_src.parent_path());
    } else {
      push_root(game_src.parent_path());
      push_root(game_src.parent_path().parent_path());
    }
  }
#if REX_PLATFORM_IOS
  if (auto docs_str = rex_ios_get_documents_dir(); !docs_str.empty()) {
    std::filesystem::path docs(docs_str);
    push_root(docs / "game");
    push_root(docs);
  }
  if (auto bundle_str = rex_ios_get_bundle_resource_dir(); !bundle_str.empty()) {
    std::filesystem::path b(bundle_str);
    push_root(b / "assets");
    push_root(b);
  }
#else
  push_root(GetRecompLauncherDataDir());
  {
    const auto exe_dir = GetExeDirectory();
    push_root(exe_dir);
    push_root(exe_dir.parent_path());
  }
  push_root(std::filesystem::current_path());
#endif

  std::filesystem::path mm_overlay_dir;
  for (const auto& root : asset_roots) {
    std::error_code ec;
    const auto cand = root / "mods" / "magical_masters";
    if (std::filesystem::is_regular_file(cand / "main.rsb", ec)) {
      mm_overlay_dir = cand;
      break;
    }
  }
  const bool mm_found = !mm_overlay_dir.empty();
  g_mm_overlay_found.store(mm_found, std::memory_order_relaxed);
  const bool enable_overlay = mm_found && (g_opt_magical_masters.load(std::memory_order_relaxed) == 0);
  config.overlay_data_root = enable_overlay ? mm_overlay_dir : std::filesystem::path{};
  config.enable_overlay = enable_overlay;
  peggle2::mm::SetModConfigured(enable_overlay);

  auto& hd_pack = peggle2::hd::GetHdTexturePack();
  hd_pack.SetSearchPaths(std::move(asset_roots));
  hd_pack.SetEnabled(g_opt_art_pack.load(std::memory_order_relaxed) == 0);
#if REX_PLATFORM_IOS
  hd_pack.PausePrewarm(g_power_mode.load() || (g_opt_low_power_scale.load() && rex_ios_power_tag()[0]));
#endif
  hd_pack.EnsureLoaded();
  rex::graphics::SetHostTextureOverrideProvider(&hd_pack);

#if REX_PLATFORM_IOS
  config.gpu_plugin.clear();
  config.graphics = rex_ios_create_graphics_system();
  config.audio_factory = [](rex::runtime::FunctionDispatcher* fd) {
    return rex_ios_create_audio_system(fd);
  };
  config.input_factory = [](bool) { return rex_ios_create_input_system(); };
#else
  config.gpu_plugin = "xenos";
#endif
  std::string replay_path = REXCVAR_GET(replay_input);
  std::string record_path = REXCVAR_GET(record_input);
  if (g_test_replay_mode.load(std::memory_order_relaxed)) {
    // Wait until Title Screen (PLAY_BTN) renders before starting replay.
  } else if (!replay_path.empty()) {
    StartInputReplay(replay_path);
  } else if (!record_path.empty()) {
    StartInputRecording(record_path);
  }
}

bool Peggle2App::OnWindowCloseRequested() {
  StopInputReplay();
  StopInputRecording();
  peggle2::native_renderer::ShutdownGlobalNativeRenderer();
  rex::graphics::SetHostTextureOverrideProvider(nullptr);
  peggle2::hd::GetHdTexturePack().Shutdown();
  rex_monitor::Shutdown();
  return true;
}

void Peggle2App::OnShutdown() {
  StopInputReplay();
  StopInputRecording();
  peggle2::native_renderer::ShutdownGlobalNativeRenderer();
  rex::graphics::SetHostTextureOverrideProvider(nullptr);
  peggle2::hd::GetHdTexturePack().Shutdown();
  rex_monitor::Shutdown();
}

void Peggle2App::OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) {
#if !REX_PLATFORM_IOS
  peggle2::InstallPeggle2CrashLogger();
  rex::ui::UnregisterBind("bind_display_refresh_rate");
  g_desktop_window = window();
  if (g_desktop_window) {
    peggle2::native_renderer::SetWindowPhysicalSize(g_desktop_window->GetActualPhysicalWidth(),
                                                     g_desktop_window->GetActualPhysicalHeight());
  }
  if (drawer) {
    g_native_preview_overlay =
        new peggle2::native_renderer::NativePreviewOverlay(drawer, immediate_drawer(), window());
    g_native_preview_overlay->SetTexFilterPoint(
        g_opt_tex.load(std::memory_order_relaxed) == kTexOverride);
    new ReXGlueSettingsDialog(drawer);
  }
#else
  if (drawer) {
    new ReXGlueSettingsDialog(drawer);
  }
#endif
#ifdef PEGGLE_HOST_KEY_TRACKER
  g_host_keys.Attach(window());
#endif
}

static std::filesystem::path ResolveGameDataFolder(const std::filesystem::path& requested) {
  auto check_candidate = [](const std::filesystem::path& raw,
                            std::filesystem::path& out) -> bool {
    if (raw.empty()) return false;
    std::error_code ec;
    const std::filesystem::path norm = NormalizeGameSourceCandidate(raw);
    if (IsValidGameDataPath(norm)) {
      out = std::filesystem::absolute(norm, ec);
      return true;
    }
    if (auto found = FindValidGameInFolder(norm); !found.empty()) {
      out = std::filesystem::absolute(found, ec);
      return true;
    }
    return false;
  };

#if REX_PLATFORM_IOS
  // iOS resolution order: (a) Documents/game/, (b) Peggle2GameBookmark, (c) bundle assets/.
  if (const std::string ios_src = rex_ios_resolve_startup_game_source(); !ios_src.empty()) {
    std::filesystem::path p(ios_src);
    if (IsValidGameDataPath(p)) return p;
  }
  if (IsValidGameDataPath(requested)) return std::filesystem::absolute(requested);
  return {};
#else
  std::filesystem::path resolved;
  const std::filesystem::path cwd = std::filesystem::current_path();
  const std::filesystem::path exe_dir = GetExeDirectory();

  // (a) Explicit CLI argument (--game, drag-and-drop positional, or runtime override)
  if (check_candidate(requested, resolved)) return resolved;
  if (const std::string cli_game = REXCVAR_GET(game); !cli_game.empty()) {
    if (check_candidate(cli_game, resolved)) return resolved;
    if (check_candidate(cwd / cli_game, resolved)) return resolved;
    if (check_candidate(exe_dir / cli_game, resolved)) return resolved;
  }
  if (!g_cli_positional_game.empty()) {
    if (check_candidate(g_cli_positional_game, resolved)) return resolved;
    if (check_candidate(cwd / g_cli_positional_game, resolved)) return resolved;
    if (check_candidate(exe_dir / g_cli_positional_game, resolved)) return resolved;
  }

  // (b) Saved game_path (or legacy game_data_root) in peggle2.toml
  for (const std::string& toml_val : {REXCVAR_GET(game_path), REXCVAR_GET(game_data_root)}) {
    if (toml_val.empty()) continue;
    if (check_candidate(toml_val, resolved)) return resolved;
    if (check_candidate(cwd / toml_val, resolved)) return resolved;
    if (check_candidate(exe_dir / toml_val, resolved)) return resolved;
  }

  // (c) Local ./game/ folder next to peggle2.exe (plus dev workspace fallbacks)
  if (check_candidate(exe_dir / "game", resolved)) return resolved;
  if (check_candidate(cwd / "game", resolved)) return resolved;
  if (check_candidate(exe_dir, resolved)) return resolved;
  if (check_candidate(cwd, resolved)) return resolved;
  if (check_candidate(exe_dir / ".." / ".." / ".." / "game", resolved)) {
    return std::filesystem::weakly_canonical(resolved);
  }
  if (check_candidate("C:/Peggle2Recomp/game", resolved)) return resolved;

  return {};
#endif
}

static std::filesystem::path ResolveConfigPath(const std::filesystem::path& requested) {
  std::error_code ec;
  if (!requested.empty() && std::filesystem::is_regular_file(requested, ec)) {
    return requested;
  }

#if REX_PLATFORM_IOS
  const std::string docs_str = rex_ios_get_documents_dir();
  const std::string bundle_str = rex_ios_get_bundle_resource_dir();
  if (!docs_str.empty()) {
    std::filesystem::path docs_toml = std::filesystem::path(docs_str) / "peggle2.toml";
    if (!std::filesystem::is_regular_file(docs_toml, ec) && !bundle_str.empty()) {
      std::filesystem::path bundle_toml = std::filesystem::path(bundle_str) / "peggle2.toml";
      if (std::filesystem::is_regular_file(bundle_toml, ec)) {
        std::filesystem::create_directories(docs_toml.parent_path(), ec);
        std::filesystem::copy_file(bundle_toml, docs_toml,
                                   std::filesystem::copy_options::skip_existing, ec);
      }
    }
    if (std::filesystem::is_regular_file(docs_toml, ec)) {
      return docs_toml;
    }
  }
  if (!bundle_str.empty()) {
    std::filesystem::path bundle_toml = std::filesystem::path(bundle_str) / "peggle2.toml";
    if (std::filesystem::is_regular_file(bundle_toml, ec)) {
      return bundle_toml;
    }
  }
#endif

#if !REX_PLATFORM_IOS
  if (const std::filesystem::path rl_dir = GetRecompLauncherDataDir(); !rl_dir.empty()) {
    std::filesystem::path rl_toml = rl_dir / "peggle2.toml";
    if (std::filesystem::is_regular_file(rl_toml, ec)) {
      return rl_toml;
    }
  }
#endif

  auto cwd = std::filesystem::current_path();
  if (std::filesystem::is_regular_file(cwd / "peggle2.toml", ec)) {
    return cwd / "peggle2.toml";
  }

  auto exe_dir = GetExeDirectory();
  if (std::filesystem::is_regular_file(exe_dir / "peggle2.toml", ec)) {
    return exe_dir / "peggle2.toml";
  }

  if (std::filesystem::is_regular_file("C:/Peggle2Recomp/peggle2/out/build/win-amd64-release/peggle2.toml", ec)) {
    return "C:/Peggle2Recomp/peggle2/out/build/win-amd64-release/peggle2.toml";
  }

  return requested;
}

void Peggle2App::OnConfigurePaths(rex::PathConfig& paths) {
  peggle2::InstallPeggle2CrashLogger();
  ArmStartupEnvWatchdogOnce();
  rex::SetBuildSha(GetAppBuildSha());
  rex::ui::Presenter::SetExternalGuestPacerActive(true);
  if (auto drag_arg = GetArgument("game"); drag_arg && !drag_arg->empty()) {
    g_cli_positional_game = *drag_arg;
  }
  if (IsEnvFlagEnabled("PEGGLE_TEST_COLLIDERS") || REXCVAR_GET(test_colliders) ||
      HasCmdFlag("--test_colliders")) {
    peggle2::cheats::g_cheats_suppressed.store(true, std::memory_order_release);
    const bool tc_log = IsEnvFlagEnabled("PEGGLE_TEST_COLLIDERS");
    if (tc_log) {
      AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log",
                      "[TC] OnConfigurePaths entered -> running RunColliderSelfCheck\n");
    }
    RunColliderSelfCheck();
    if (tc_log) {
      AppendTcFileLog("C:/Peggle2Recomp/tc_audit.log",
                      "[TC] OnConfigurePaths complete -> TerminateProcess(0)\n");
    }
    fflush(stdout);
    ForceTerminateProcess(0);
  }
#if REX_PLATFORM_IOS
  if (auto docs_str = rex_ios_get_documents_dir(); !docs_str.empty()) {
    std::filesystem::path docs(docs_str);
    paths.user_data_root = docs / "UserData";
    paths.cache_root = docs / "cache";
    if (paths.config_path.empty() || paths.config_path.parent_path() == GetExeDirectory()) {
      paths.config_path = docs / "peggle2.toml";
    }
  }
#else
  const std::filesystem::path rl_dir = GetRecompLauncherDataDir();
  if (!rl_dir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(rl_dir, ec);
    paths.user_data_root = rl_dir;
    paths.cache_root = rl_dir / "cache";
    std::filesystem::create_directories(paths.cache_root, ec);
    if (rex::cvar::GetFlagSource("log_file") != rex::cvar::Source::kCommandLine &&
        REXCVAR_GET(log_file).empty()) {
      rex::cvar::SetFlagByName("log_file", (rl_dir / "peggle2.log").string());
    }
    const std::filesystem::path rl_toml = rl_dir / "peggle2.toml";
    if (!std::filesystem::is_regular_file(rl_toml, ec)) {
      const std::filesystem::path bundled_toml = GetExeDirectory() / "peggle2.toml";
      if (std::filesystem::is_regular_file(bundled_toml, ec)) {
        std::filesystem::copy_file(bundled_toml, rl_toml,
                                   std::filesystem::copy_options::skip_existing, ec);
      }
    }
    if ((paths.config_path.empty() || paths.config_path.parent_path() == GetExeDirectory()) &&
        std::filesystem::is_regular_file(rl_toml, ec)) {
      paths.config_path = rl_toml;
    }
  }
#endif
  paths.config_path = ResolveConfigPath(paths.config_path);
  if (paths.config_path.empty()) {
#if !REX_PLATFORM_IOS
    paths.config_path = (!rl_dir.empty() ? rl_dir : GetExeDirectory()) / "peggle2.toml";
#else
    paths.config_path = GetExeDirectory() / "peggle2.toml";
#endif
  }
  g_active_config_path = paths.config_path;
  if (std::filesystem::exists(paths.config_path)) {
    rex::cvar::LoadConfig(paths.config_path);
  }
#if REX_PLATFORM_IOS
  if (REXCVAR_GET(license_mask) == 0u) {
    rex::cvar::SetFlagByName("license_mask", "1");
  }
#endif
  std::filesystem::path settings_dir = paths.config_path.empty()
      ? GetWritableAppDirectory()
      : paths.config_path.parent_path();
#if REX_PLATFORM_IOS
  if (auto docs_str = rex_ios_get_documents_dir(); !docs_str.empty()) {
    settings_dir = std::filesystem::path(docs_str);
  }
#else
  if (!rl_dir.empty()) settings_dir = rl_dir;
  else if (settings_dir.empty()) settings_dir = GetExeDirectory();
#endif
  LoadUserSettings(settings_dir / "peggle2_settings.ini");
  if (rex::cvar::HasNonDefaultValue("target_fps")) {
    if (int idx = TargetFpsIndexFromHz(REXCVAR_GET(target_fps)); idx >= 0) {
      g_target_fps_index.store(idx, std::memory_order_relaxed);
    }
  } else if (rex::cvar::HasNonDefaultValue("TargetFPS")) {
    if (int idx = TargetFpsIndexFromHz(REXCVAR_GET(TargetFPS)); idx >= 0) {
      g_target_fps_index.store(idx, std::memory_order_relaxed);
    }
  }
#if !REX_PLATFORM_IOS
  if (rex::cvar::GetFlagSource("gpu_backend") == rex::cvar::Source::kCommandLine) {
    const std::string cli_backend = REXCVAR_QUERY(std::string, gpu_backend);
    g_opt_graphics_api.store((cli_backend == "vulkan") ? kApiVulkan : kApiD3D12,
                             std::memory_order_relaxed);
  } else if (g_ini_had_graphics_api) {
    ApplyGraphicsApiSetting(g_opt_graphics_api.load(std::memory_order_relaxed), false);
  } else if (rex::cvar::HasNonDefaultValue("gpu_backend")) {
    const std::string cfg_backend = REXCVAR_QUERY(std::string, gpu_backend);
    g_opt_graphics_api.store((cfg_backend == "vulkan") ? kApiVulkan : kApiD3D12,
                             std::memory_order_relaxed);
  }
  const bool cfg_is_vk = (REXCVAR_QUERY(std::string, gpu_backend) == "vulkan");
  if (!g_ini_had_edram_mode) {
    if (cfg_is_vk && rex::cvar::HasNonDefaultValue("render_target_path_vulkan")) {
      const std::string p = REXCVAR_QUERY(std::string, render_target_path_vulkan);
      if (p == "fbo") g_opt_edram_mode.store(kEdramRtv, std::memory_order_relaxed);
      else if (p == "fsi") g_opt_edram_mode.store(kEdramRov, std::memory_order_relaxed);
      else g_opt_edram_mode.store(kEdramAuto, std::memory_order_relaxed);
    } else if (!cfg_is_vk && rex::cvar::HasNonDefaultValue("render_target_path_d3d12")) {
      const std::string p = REXCVAR_QUERY(std::string, render_target_path_d3d12);
      if (p == "rtv") g_opt_edram_mode.store(kEdramRtv, std::memory_order_relaxed);
      else if (p == "rov") g_opt_edram_mode.store(kEdramRov, std::memory_order_relaxed);
      else g_opt_edram_mode.store(kEdramAuto, std::memory_order_relaxed);
    }
  }
  ApplyEdramModeSetting(g_opt_edram_mode.load(std::memory_order_relaxed), false);
  if (!g_ini_had_tex && rex::cvar::HasNonDefaultValue("present_effect")) {
    const std::string eff = REXCVAR_QUERY(std::string, present_effect);
    if (eff == "bilinear") g_opt_tex.store(kTexOriginal, std::memory_order_relaxed);
    else if (eff == "cas") g_opt_tex.store(kTexAniso, std::memory_order_relaxed);
    else if (eff == "fsr") g_opt_tex.store(kTexFsr, std::memory_order_relaxed);
    else if (eff == "point") g_opt_tex.store(kTexOverride, std::memory_order_relaxed);
  }
  if (!g_ini_had_fsr_sharp && rex::cvar::HasNonDefaultValue("present_fsr_sharpness_reduction")) {
    const double sr = REXCVAR_QUERY(double, present_fsr_sharpness_reduction);
    g_opt_fsr_sharp.store(FsrSharpnessIndexFromReduction(sr), std::memory_order_relaxed);
  }
  ApplyTexFilterSetting(g_opt_tex.load(std::memory_order_relaxed), false);
  if (rex::cvar::GetFlagSource("renderer") == rex::cvar::Source::kCommandLine ||
      (!g_ini_had_renderer && rex::cvar::HasNonDefaultValue("renderer"))) {
    const std::string ren_cli = REXCVAR_QUERY(std::string, renderer);
    const bool want_xenos = (ren_cli == "xenos" || ren_cli == "1");
    g_opt_renderer.store(want_xenos ? peggle2::native_renderer::kRendererXenos
                                    : peggle2::native_renderer::kRendererNative,
                         std::memory_order_relaxed);
  }

  // Desktop Extreme Fever dips slightly over 16ms on the guest thread; default frameskip off.
  if (!rex::cvar::HasNonDefaultValue("adaptive_frameskip")) {
    rex::cvar::SetFlagByName("adaptive_frameskip", "false");
  }
#endif
  peggle2::native_renderer::SetResolutionScaleOption(g_opt_res.load(std::memory_order_relaxed));
  ApplyRendererSetting(g_opt_renderer.load(std::memory_order_relaxed), false);
  if (HasCmdFlag("--test_cheats") || IsEnvFlagEnabled("PEGGLE_TEST_CHEATS")) {
    peggle2::cheats::ArmAutomatedTestSuite();
  }
  if (IsTestReplayMode()) {
    const uint64_t boot_ms = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    g_test_replay_boot_ms.store(boot_ms, std::memory_order_relaxed);
    g_test_replay_started.store(false, std::memory_order_relaxed);
    g_test_replay_mode.store(true, std::memory_order_relaxed);
    g_opt_ui_colliders.store(kCollidersOn, std::memory_order_relaxed);
#if REX_PLATFORM_IOS
    std::string audit_path = rex_ios_get_documents_dir();
    audit_path = audit_path.empty() ? std::string("replay_hitbox_audit.log")
                                    : (audit_path + "/replay_hitbox_audit.log");
    rex_monitor::EnableReplayHitboxAudit(true, audit_path.c_str());
#else
    rex_monitor::EnableReplayHitboxAudit(true, "replay_hitbox_audit.log");
#endif
    printf("[TEST-REPLAY] Enabled auto-replay mode (colliders=On, timeout=55s)\n");
    fflush(stdout);
  }
#if REX_PLATFORM_IOS
  g_target_fps_index.store(TargetFpsIndexFromHz(kFpsPresets[g_target_fps_index.load()].hz));
#else
  if (g_target_fps_index.load(std::memory_order_relaxed) == kFps30) {
    g_target_fps_index.store(kDefaultTargetFpsIdx, std::memory_order_relaxed);
  }
#endif
  const uint32_t startup_hz = GetActiveTargetFps();
  const int startup_vsync = g_opt_vsync.load(std::memory_order_relaxed);
  rex::cvar::SetFlagByName("vsync", startup_vsync == kVSyncOn ? "true" : "false");
  rex::cvar::SetFlagByName("VSyncInterval", startup_vsync == kVSyncOn ? "1" : "0");
  rex::cvar::SetFlagByName("TargetFPS", std::to_string(startup_hz));
  rex::cvar::SetFlagByName("target_fps", std::to_string(startup_hz));
  rex::cvar::SetFlagByName("display_refresh_rate", std::to_string(startup_hz));
  rex::cvar::SetFlagByName("video_mode_refresh_rate", "60");
  rex::cvar::SetFlagByName("guest_time_scalar", "1.0");
#if REX_PLATFORM_IOS
  rex_ios_set_target_fps(startup_hz);
#endif
  paths.game_data_root = ResolveGameDataFolder(paths.game_data_root);
  g_configured_game_root = paths.game_data_root;
}

std::optional<rex::PathConfig> Peggle2App::OnFinalizePaths(const rex::PathConfig& defaults, std::function<void(rex::PathConfig)> resume) {
  rex::PathConfig resolved = defaults;
  resolved.config_path = ResolveConfigPath(resolved.config_path);
  if (resolved.config_path.empty()) {
#if REX_PLATFORM_IOS
    std::string docs = rex_ios_get_documents_dir();
    resolved.config_path = (!docs.empty() ? std::filesystem::path(docs) : GetExeDirectory()) / "peggle2.toml";
#else
    resolved.config_path = GetWritableAppDirectory() / "peggle2.toml";
#endif
  }
  g_active_config_path = resolved.config_path;
  resolved.game_data_root = ResolveGameDataFolder(resolved.game_data_root);

  if (REXCVAR_GET(locate_game) || !IsValidGameDataPath(resolved.game_data_root)) {
    g_locate_state.mid_session = false;
    g_locate_state.defaults = resolved;
    g_locate_state.resume = std::move(resume);
    std::string initial = resolved.game_data_root.string();
    snprintf(g_locate_state.path_buf, sizeof(g_locate_state.path_buf), "%s", initial.c_str());
    g_locate_state.needs_validate = true;
    g_locate_state.active.store(true, std::memory_order_release);
#if REX_PLATFORM_IOS
    rex_ios_present_game_picker(false, [](const std::string& chosen_path) {
      if (chosen_path.empty()) return;
      rex::PathConfig next_paths = g_locate_state.defaults;
      next_paths.game_data_root = std::filesystem::path(chosen_path);
      SaveGameDataRootToToml(next_paths.config_path, next_paths.game_data_root);
      rex_ios_init_vfs_case_map_for_path(chosen_path);
      auto resume_cb = std::move(g_locate_state.resume);
      g_locate_state.active.store(false, std::memory_order_release);
      if (resume_cb) {
        resume_cb(std::move(next_paths));
      }
    });
#endif
    return std::nullopt;
  }
  g_active_game_source = resolved.game_data_root;
#if REX_PLATFORM_IOS
  rex_ios_init_vfs_case_map_for_path(resolved.game_data_root.string());
#endif
  if (rex::GetBootTelemetrySnapshot().bundle_assets == 0) {
    std::error_code ec;
    if (std::filesystem::is_directory(resolved.game_data_root, ec)) {
      uint32_t asset_count = 0;
      for (const auto& entry :
           std::filesystem::recursive_directory_iterator(resolved.game_data_root, ec)) {
        if (entry.is_regular_file(ec)) ++asset_count;
      }
      rex::SetBundleAssetCount(asset_count);
    } else if (std::filesystem::is_regular_file(resolved.game_data_root, ec)) {
      rex::SetBundleAssetCount(1);
    }
  }
  return resolved;
}

// ---------------------------------------------------------------------------
// Background Telemetry Reporter & Hotkey Watcher
// ---------------------------------------------------------------------------
static std::thread g_cadence_reporter([] {
    peggle2::ConfigureBackgroundThread();
  static uint64_t last_rendered_count = 0;
  static uint64_t last_host_count = 0;
  static uint64_t last_vdswap_entry_count = 0;
  static uint64_t last_vblank_count = 0;
  auto next_report_tp = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (true) {
    std::this_thread::sleep_until(next_report_tp);
    const auto now_tp = std::chrono::steady_clock::now();
    next_report_tp += std::chrono::seconds(1);
    if (now_tp > next_report_tp + std::chrono::seconds(1)) {
      next_report_tp = now_tp + std::chrono::seconds(1);
    }
    if (rex::IsAppBackgroundPaused()) continue;
    static const bool s_test_achiev = IsEnvFlagEnabled("PEGGLE_TEST_ACHIEVEMENTS");
    static bool s_test_achiev_done = false;
    if (s_test_achiev && !s_test_achiev_done &&
        rex::ui::Presenter::rendered_frame_count() >= 60) {
      if (auto* rt = rex::Runtime::instance()) {
        if (auto* ks = rt->kernel_state()) {
          if (!ks->loaded_achievements().empty()) {
            s_test_achiev_done = true;
            for (const uint32_t id : {29u, 22u, 28u, 1u}) {
              ks->UnlockAchievement(id);
            }
            printf("[TEST-ACHIEV] Triggered UnlockAchievement(29, 22, 28, 1)\n");
            fflush(stdout);
          }
        }
      }
    }
    if (g_test_replay_mode.load(std::memory_order_relaxed)) {
      const uint64_t boot_ms = g_test_replay_boot_ms.load(std::memory_order_relaxed);
      const uint64_t now_ms = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count());
      if (boot_ms != 0 && now_ms > boot_ms && (now_ms - boot_ms) >= 55000ull) {
        TriggerTestReplayExit("55s safety timeout", 0);
      }
    }
    uint64_t cur_rendered = rex::ui::Presenter::rendered_frame_count();
    uint32_t ren = static_cast<uint32_t>(cur_rendered - last_rendered_count);
    last_rendered_count = cur_rendered;

    uint64_t cur_host = rex::ui::Presenter::host_present_count();
    uint32_t host = static_cast<uint32_t>(cur_host - last_host_count);
    last_host_count = cur_host;

    const rex::RexBootTelemetrySnapshot tel_snap = rex::GetBootTelemetrySnapshot();
    const uint64_t cur_vdswap_entry = tel_snap.vd_swaps;
    const uint32_t vdswap_hz = static_cast<uint32_t>(cur_vdswap_entry - last_vdswap_entry_count);
    last_vdswap_entry_count = cur_vdswap_entry;

    const uint64_t cur_vblank = tel_snap.vblanks;
    const uint32_t vblank_hz = static_cast<uint32_t>(cur_vblank - last_vblank_count);
    last_vblank_count = cur_vblank;

    static uint64_t last_gpuswap_count = 0;
    rex::system::CommandProcessorHangState cp{};
    bool has_cp = false;
    if (auto* rt = rex::Runtime::instance()) {
      if (auto* gs = rt->graphics_system()) {
        has_cp = gs->GetCommandProcessorHangState(cp);
      }
    }
    const uint64_t cur_gpuswap = has_cp ? cp.refresh_guest_output_count : 0;
    const uint32_t gpuswap_hz = static_cast<uint32_t>(cur_gpuswap - last_gpuswap_count);
    last_gpuswap_count = cur_gpuswap;
    if (has_cp) {
      g_rate_gpu_draws_hz.store(cp.gpu_draws_per_sec, std::memory_order_relaxed);
      g_rate_gpu_resolves_hz.store(cp.gpu_resolves_per_sec, std::memory_order_relaxed);
      g_gpu_early_returns.store(cp.issue_swap_early_returns, std::memory_order_relaxed);
      g_gpu_fence_timeouts.store(cp.fence_timeout_count, std::memory_order_relaxed);
      g_gpu_device_lost.store(cp.device_lost ? 1 : 0, std::memory_order_relaxed);
    }

    uint32_t f2 = g_f2c8_updates.exchange(0);
    uint32_t hook_hz = g_vdswap_calls.exchange(0, std::memory_order_relaxed);
    uint32_t guest_fps_val = (f2 > 0) ? f2 : hook_hz;
    g_rate_hook_hz.store(hook_hz, std::memory_order_relaxed);
    g_rate_vdswap_hz.store(vdswap_hz, std::memory_order_relaxed);
    g_rate_gpuswap_hz.store(gpuswap_hz, std::memory_order_relaxed);
    g_rate_vblank_hz.store(vblank_hz, std::memory_order_relaxed);
    g_rate_present_hz.store(host, std::memory_order_relaxed);
    g_telemetry_rendered_fps.store((float)ren, std::memory_order_relaxed);
    g_telemetry_host_fps.store((float)host, std::memory_order_relaxed);
    g_telemetry_sim_fps.store((float)guest_fps_val, std::memory_order_relaxed);

    FrameTimeSummary gft = g_guest_ft_window.Consume();
    FrameTimeSummary hft = g_host_ft_window.Consume();
    if (hft.count > 0) {
      g_telemetry_host_p99_ms.store(hft.p99, std::memory_order_relaxed);
      g_telemetry_host_max_ms.store(hft.max, std::memory_order_relaxed);
    }
    if (gft.count > 0) {
    g_guest_median_ms.store(gft.p50);
      g_telemetry_guest_p99_ms.store(gft.p99, std::memory_order_relaxed);
      g_telemetry_guest_max_ms.store(gft.max, std::memory_order_relaxed);
    }

    rex::ui::ProfilingHudMetrics pm{};
    const bool has_pm = rex::ui::Presenter::GetActiveProfilingHudMetrics(pm);
    int fps_idx = g_target_fps_index.load(std::memory_order_relaxed);
    float speed = (guest_fps_val > 0) ? ((float)guest_fps_val / 60.0f) : 1.00f;

    // Print only the first report and seconds where something looks wrong, or every
    // second with PEGGLE_CADENCE=1. A ~400-character line every second keeps a
    // terminal emulator busy re-wrapping it for as long as the game runs.
    static const bool s_cadence_verbose = IsEnvFlagEnabled("PEGGLE_CADENCE");
    static bool s_cadence_first = true;
    static uint64_t s_last_early_returns = 0;
    static uint64_t s_last_fence_timeouts = 0;
    const bool new_gpu_errors = cp.issue_swap_early_returns != s_last_early_returns ||
                                cp.fence_timeout_count != s_last_fence_timeouts ||
                                cp.device_lost;
    s_last_early_returns = cp.issue_swap_early_returns;
    s_last_fence_timeouts = cp.fence_timeout_count;
    // 40 Hz mode skips every third swap's present on purpose.
    const uint32_t expected_gpuswap_hz =
        (GetActiveTargetFps() == 40) ? vdswap_hz * 2 / 3 : vdswap_hz;
    const auto nt_cad = rex::ui::Presenter::GetNativeRendererTelemetry();
    const bool native_bypass_cad = (nt_cad.active && nt_cad.bypass_effective);
    const auto wakes = g_pacer_wakes.exchange(0, std::memory_order_relaxed);
    unsigned draws = cp.gpu_draws_per_sec;
#if !REX_PLATFORM_IOS
    const unsigned native_draws = TakeNativeUiDrawCount();
    if (native_bypass_cad) draws = native_draws;
#endif
    const bool cadence_abnormal =
        (guest_fps_val > 0 && std::fabs(speed - 1.0f) > 0.02f) ||
        hft.over33 > 0 || gft.over20 > 0 ||
        (!native_bypass_cad && (gpuswap_hz + 2 < expected_gpuswap_hz || new_gpu_errors));
    if (!s_cadence_verbose && !s_cadence_first && !cadence_abnormal) continue;
    s_cadence_first = false;

    printf("[Framerate Mode: %s | Ren=%s | API=%s | Filter=%s | RT=%s] CADENCE 1s: Rates: Hook=%u VdSwap=%u GpuSwap=%u VBlank=%u Present=%u Build=%s | "
             "Gpu(Draws=%u XenosDraws=%u Res=%u Early=%llu Tmo=%llu Lost=%d) | "
           "Rendered=%u Sim=%u (%.2fx speed) | "
           "HostFT(p50=%.2f p95=%.2f p99=%.2f max=%.2f >20ms=%u >33ms=%u) | "
           "GuestFT(p50=%.2f p95=%.2f p99=%.2f max=%.2f >20ms=%u) | "
             "PacerWakes=%u Perf(cpu=%.2f pres=%.2f nat=%.2f) XenosBypass=%s\n",
           kFpsPresets[fps_idx].name,
           native_bypass_cad ? "Native" : "Xenos",
#if !REX_PLATFORM_IOS
           GetActiveGraphicsApiName(),
#else
           "Metal",
#endif
           GetTexFilterName(g_opt_tex.load(std::memory_order_relaxed)),
           rex::GetRuntimeBuildTag(),
           hook_hz, vdswap_hz, gpuswap_hz, vblank_hz, host, GetAppBuildSha(),
             draws, cp.gpu_draws_per_sec,
           cp.gpu_resolves_per_sec,
           static_cast<unsigned long long>(cp.issue_swap_early_returns),
           static_cast<unsigned long long>(cp.fence_timeout_count),
           cp.device_lost ? 1 : 0,
           ren, guest_fps_val, speed,
           hft.p50, hft.p95, hft.p99, hft.max, hft.over20, hft.over33,
           gft.p50, gft.p95, gft.p99, gft.max, gft.over20,
             wakes,
           has_pm ? pm.avg_cpu_ms : -1.0f, has_pm ? pm.avg_present_ms : -1.0f,
             native_bypass_cad ? nt_cad.native_frame_ms : -1.0f, native_bypass_cad ? "ON" : "OFF");
    fflush(stdout);
  }
});
// The reporter loops forever and is never joined; detach it so static
// destruction at exit does not hit std::thread::~thread() -> std::terminate().
static const bool g_cadence_reporter_detached = (g_cadence_reporter.detach(), true);

// ---------------------------------------------------------------------------
// XAudio2 Chamberlin SVF Biquad Stability Hook (0x82332838)
// Prevents NaN/Inf delay state latchup on boulder multi-peg hits (which pause menu clears).
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_82332838);
extern "C" REX_FUNC(sub_82332838) {
  REX_FUNC_PROLOGUE();
  uint32_t svf_obj = ctx.r3.u32;
  uint32_t out_desc = ctx.r7.u32;
  uint32_t channels = svf_obj ? REX_LOAD_U32(svf_obj + 96) : 0;

  auto sanitize_delay_pair = [&](uint32_t obj, uint32_t ch_count) {
    if (!obj || ch_count == 0 || ch_count > 8) return;
    uint32_t lp_ptr = REX_LOAD_U32(obj + 84);
    uint32_t bp_ptr = REX_LOAD_U32(obj + 88);
    bool corrupted = false;
    for (uint32_t ptr : { lp_ptr, bp_ptr }) {
      if (!ptr) continue;
      for (uint32_t c = 0; c < ch_count; ++c) {
        float s = std::bit_cast<float>(REX_LOAD_U32(ptr + c * 4));
        if (!std::isfinite(s) || std::abs(s) > 32.0f) {
          corrupted = true;
          break;
        }
      }
      if (corrupted) break;
    }
    if (corrupted) {
      for (uint32_t ptr : { lp_ptr, bp_ptr }) {
        if (!ptr) continue;
        for (uint32_t c = 0; c < ch_count; ++c) {
          REX_STORE_U32(ptr + c * 4, 0);
        }
      }
    }
  };

  if (svf_obj) {
    uint32_t filter_type = REX_LOAD_U32(svf_obj + 160);
    float one_over_q = std::bit_cast<float>(REX_LOAD_U32(svf_obj + 164));
    float frequency = std::bit_cast<float>(REX_LOAD_U32(svf_obj + 168));
    one_over_q = std::isfinite(one_over_q) ? std::clamp(one_over_q, 0.01f, 1.5f) : 1.0f;
    frequency = std::isfinite(frequency) ? std::clamp(frequency, 0.001f, 1.0f) : 1.0f;
    // Keep Chamberlin SVF stable (f * (f + 1/Q) < 2) when active filter is engaged.
    if (filter_type != 0 && !(frequency == 1.0f && one_over_q == 1.0f)) {
      float max_stable_f = 0.5f * (std::sqrt(one_over_q * one_over_q + 7.92f) - one_over_q);
      frequency = std::min(frequency, max_stable_f);
    }
    REX_STORE_U32(svf_obj + 164, std::bit_cast<uint32_t>(one_over_q));
    REX_STORE_U32(svf_obj + 168, std::bit_cast<uint32_t>(frequency));
    sanitize_delay_pair(svf_obj, channels);
  }

  __imp__sub_82332838(ctx, base);

  if (svf_obj) {
    sanitize_delay_pair(svf_obj, channels);
  }
  if (out_desc && channels > 0 && channels <= 8) {
    uint32_t out_buf = REX_LOAD_U32(out_desc + 0);
    uint32_t out_valid = REX_LOAD_U32(out_desc + 4);
    uint32_t out_frames = REX_LOAD_U32(out_desc + 8);
    if (out_buf && out_valid && out_frames > 0 && out_frames <= 1024) {
      uint32_t total = out_frames * channels;
      for (uint32_t i = 0; i < total; ++i) {
        float s = std::bit_cast<float>(REX_LOAD_U32(out_buf + i * 4));
        if (!std::isfinite(s)) {
          REX_STORE_U32(out_buf + i * 4, 0);
        } else if (std::abs(s) > 1.0f) {
          REX_STORE_U32(out_buf + i * 4, std::bit_cast<uint32_t>(std::tanhf(s)));
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Layer 1 Guest Hooks: Turret (0x8223BD10 / 0x821A7398) + Input + UI Focus
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_8223BD10);
DECLARE_REX_FUNC(sub_821A7398);
extern "C" REX_FUNC(sub_8223BD10) {
  REX_FUNC_PROLOGUE();
  ScopedMainThreadStage stage_guard("sub_8223BD10");
  uint32_t board_obj = ctx.r3.u32;
  g_last_board_obj.store(board_obj, std::memory_order_relaxed);
  g_guest_gameplay_frame_tick.store(
      g_current_frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
  __imp__sub_8223BD10(ctx, base);
  peggle2::cheats::NotifyBoardTick(board_obj);
  if (!board_obj) return;
  uint32_t gun_ptr = REX_LOAD_U32(board_obj + 204);
  if (!gun_ptr) return;
  int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
  g_last_aim_update_ms.store(now_ms, std::memory_order_relaxed);

  // Track Balljector gun state (gun+528 BE: 0=idle/intro/in-flight, 2=loading, 3=ready, 4=firing) adopted from peggle2-mac.
  static uint32_t s_prev_gun_ptr = 0;
  static int64_t s_prev_aim_ms = 0;
  static bool s_gun_fired = false;
  if (gun_ptr != s_prev_gun_ptr || (now_ms - s_prev_aim_ms) > 250) {
    s_gun_fired = false;
    s_prev_gun_ptr = gun_ptr;
  }
  s_prev_aim_ms = now_ms;
  const uint32_t gun_state = REX_LOAD_U32(gun_ptr + 528);
  if (gun_state == 4) {
    s_gun_fired = true;
  }
  const bool aimable = (gun_state == 2 || gun_state == 3 || (gun_state == 0 && s_gun_fired));

  float prev_x = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 536));
  float prev_y = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 540));
  float cur_angle = std::atan2(prev_x, prev_y);
  bool locked = g_mouse_direct_active.load(std::memory_order_relaxed) && aimable;

  if (locked) {
    float angle = g_mouse_target_angle.load(std::memory_order_relaxed);
    float target_x = std::sin(angle);
    float target_y = std::cos(angle);
    uint32_t saved_r1 = ctx.r1.u32;
    uint32_t vec_ptr = saved_r1 - 16;
    ctx.r1.u32 = saved_r1 - 128;
    REX_STORE_U32(vec_ptr + 0, std::bit_cast<uint32_t>(target_x));
    REX_STORE_U32(vec_ptr + 4, std::bit_cast<uint32_t>(target_y));
    ctx.r3.u64 = gun_ptr;
    ctx.r4.u64 = vec_ptr;
    __imp__sub_821A7398(ctx, base);
    ctx.r1.u32 = saved_r1;
    if (std::abs(target_x - prev_x) > 1e-4f || std::abs(target_y - prev_y) > 1e-4f) {
      REX_STORE_U8(board_obj + 9, 1);
    }
  }

  float cur_x = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 536));
  float cur_y = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 540));
  float final_angle = std::atan2(cur_x, cur_y);
  g_real_guest_turret_angle.store(final_angle, std::memory_order_relaxed);
  rex_monitor::NotifyGameplayTurretTick(gun_ptr, cur_angle, final_angle, locked);
}

extern "C" REX_FUNC(sub_821A7398) {
  REX_FUNC_PROLOGUE();
  __imp__sub_821A7398(ctx, base);
  uint32_t gun_ptr = ctx.r3.u32;
  if (gun_ptr >= 0x40000000u && gun_ptr < 0x7FFF0000u) {
    float cx = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 536));
    float cy = std::bit_cast<float>(REX_LOAD_U32(gun_ptr + 540));
    rex_monitor::NotifyGameplayTurretTick(gun_ptr, std::atan2(cx, cy), std::atan2(cx, cy), false);
  }
}

DECLARE_REX_FUNC(sub_8245F948);
extern "C" REX_FUNC(sub_8245F948) {
  REX_FUNC_PROLOGUE();
  uint32_t mgr = ctx.r3.u32;
  uint32_t r4 = ctx.r4.u32;
  __imp__sub_8245F948(ctx, base);
  if (mgr >= 0x40000000u && mgr < 0x7FFF0000u) {
    uint16_t btns = REX_LOAD_U16(mgr + 556);
    static std::unordered_map<uint32_t, uint16_t> s_prev_btns_by_mgr;
    uint16_t& prev_btns = s_prev_btns_by_mgr[mgr];
    if (btns != prev_btns) {
      rex_monitor::RecordGuestInputCall("sub_8245F948_GamepadMgr", 0x8245F948, mgr, r4,
                                        ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                                        ctx.r9.u32, ctx.r10.u32, ctx.f1.f64, ctx.f2.f64,
                                        ctx.f3.f64, ctx.f4.f64, base, mgr + 552, btns,
                                        true);
      prev_btns = btns;
    }
  }
}

DECLARE_REX_FUNC(sub_82490FA8);
extern "C" REX_FUNC(sub_82490FA8) {
  REX_FUNC_PROLOGUE();
  rex_monitor::RecordGuestInputCall("sub_82490FA8_BtnDown", 0x82490FA8, ctx.r3.u32, ctx.r4.u32,
                                    ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                    ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                    base, ctx.r3.u32, uint16_t(ctx.r4.u32), true);
  __imp__sub_82490FA8(ctx, base);
}

DECLARE_REX_FUNC(sub_82491000);
extern "C" REX_FUNC(sub_82491000) {
  REX_FUNC_PROLOGUE();
  rex_monitor::RecordGuestInputCall("sub_82491000_BtnUp", 0x82491000, ctx.r3.u32, ctx.r4.u32,
                                    ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                    ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                    base, ctx.r3.u32, uint16_t(ctx.r4.u32), false);
  __imp__sub_82491000(ctx, base);
}

DECLARE_REX_FUNC(sub_82491058);
extern "C" REX_FUNC(sub_82491058) {
  REX_FUNC_PROLOGUE();
  if (std::abs(ctx.f1.f64) > 0.1) {
    rex_monitor::RecordGuestInputCall("sub_82491058_Trigger", 0x82491058, ctx.r3.u32, ctx.r4.u32,
                                      ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                      ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                      base, ctx.r3.u32, 0, false);
  }
  __imp__sub_82491058(ctx, base);
}

DECLARE_REX_FUNC(sub_824910D0);
extern "C" REX_FUNC(sub_824910D0) {
  REX_FUNC_PROLOGUE();
  if (std::abs(ctx.f1.f64) > 0.15) {
    rex_monitor::RecordGuestInputCall("sub_824910D0_StickAxis", 0x824910D0, ctx.r3.u32, ctx.r4.u32,
                                      ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                      ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                      base, ctx.r3.u32, 0, false);
  }
  __imp__sub_824910D0(ctx, base);
}

DECLARE_REX_FUNC(sub_821C2720);
extern "C" REX_FUNC(sub_821C2720) {
  REX_FUNC_PROLOGUE();
  uint32_t obj = ctx.r3.u32;
  uint32_t vt = (obj >= 0x40000000u && obj < 0x7FFF0000u) ? REX_LOAD_U32(obj) : 0;
  rex_monitor::ReportGuestWidget(obj, vt, 0, 0, 0, 0, false, true, "InFocusEnter");
  rex_monitor::RecordGuestInputCall("sub_821C2720_InFocusEnter", 0x821C2720, obj, ctx.r4.u32,
                                    ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                    ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                    base, obj, 0, false);
  __imp__sub_821C2720(ctx, base);
}

DECLARE_REX_FUNC(sub_821C24C8);
extern "C" REX_FUNC(sub_821C24C8) {
  REX_FUNC_PROLOGUE();
  uint32_t obj = ctx.r3.u32;
  uint32_t vt = (obj >= 0x40000000u && obj < 0x7FFF0000u) ? REX_LOAD_U32(obj) : 0;
  rex_monitor::ReportGuestWidget(obj, vt, 0, 0, 0, 0, false, false, "InFocusExit");
  rex_monitor::RecordGuestInputCall("sub_821C24C8_InFocusExit", 0x821C24C8, obj, ctx.r4.u32,
                                    ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                    ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                    base, obj, 0, false);
  __imp__sub_821C24C8(ctx, base);
}

DECLARE_REX_FUNC(sub_821F0AA8);
extern "C" REX_FUNC(sub_821F0AA8) {
  REX_FUNC_PROLOGUE();
  uint32_t obj = ctx.r3.u32;
  uint32_t vt = (obj >= 0x40000000u && obj < 0x7FFF0000u) ? REX_LOAD_U32(obj) : 0;
  rex_monitor::ReportGuestWidget(obj, vt, 0, 0, 0, 0, false, false, "LevelSelectLayout");
  rex_monitor::RecordGuestInputCall("sub_821F0AA8_LevelSelectLayout", 0x821F0AA8, obj, ctx.r4.u32,
                                    ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32,
                                    ctx.r10.u32, ctx.f1.f64, ctx.f2.f64, ctx.f3.f64, ctx.f4.f64,
                                    base, ctx.r4.u32, 0, false);
  __imp__sub_821F0AA8(ctx, base);
}

DECLARE_REX_FUNC(sub_8241C5F8);
extern "C" REX_FUNC(sub_8241C5F8) {
  REX_FUNC_PROLOGUE();
  uint32_t obj = ctx.r3.u32;
  __imp__sub_8241C5F8(ctx, base);
  uint32_t ret = ctx.r3.u32;
  if (ret >= 0x40000000u && ret < 0x7FFF0000u) {
    uint32_t vt = REX_LOAD_U32(ret);
    rex_monitor::ReportGuestWidget(ret, vt, 0, 0, 0, 0, false, false, "UILayoutContainer");
  }
}

// ---------------------------------------------------------------------------
// Gamepad polling & input injection (0x8260D410)
// ---------------------------------------------------------------------------
DECLARE_REX_FUNC(sub_8260D410);
static std::atomic<int> g_wheel_delta{0};

#ifdef _WIN32
static LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
  if (nCode == HC_ACTION && wParam == WM_MOUSEWHEEL) {
    auto* p = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
    if (p) {
      int delta = GET_WHEEL_DELTA_WPARAM(p->mouseData);
      g_wheel_delta.fetch_add(delta, std::memory_order_relaxed);
    }
  }
  return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

static std::thread g_mouse_hook_thread([] {
  HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleW(nullptr), 0);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  if (hook) {
    UnhookWindowsHookEx(hook);
  }
});
#endif

extern "C" REX_FUNC(sub_8260D410) {
  REX_FUNC_PROLOGUE();
  ScopedMainThreadStage stage_guard("sub_8260D410");
  uint32_t user_index = ctx.r3.u32;
  uint32_t state_ptr = ctx.r4.u32;
  __imp__sub_8260D410(ctx, base);

  if (state_ptr && user_index == 0) {
    static uint32_t s_virtual_packet = 1000;
    static uint16_t s_prev_written_buttons = 0;
    static uint8_t s_prev_written_lt = 0;
    static uint8_t s_prev_written_rt = 0;
    static int16_t s_prev_written_lx = 0;
    static int16_t s_prev_written_ly = 0;
    static int16_t s_prev_written_rx = 0;
    static int16_t s_prev_written_ry = 0;
    static uint16_t s_prev_any_dpad = 0;

    uint16_t combined_buttons = 0;
    uint8_t combined_lt = 0;
    uint8_t combined_rt = 0;
    int16_t combined_lx = 0;
    int16_t combined_ly = 0;
    int16_t combined_rx = 0;
    int16_t combined_ry = 0;

    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    bool in_gameplay = rex_monitor::IsInGameplay() &&
                       (rex_monitor::GetCurrentScreenId() == SCREEN_GAMEPLAY);
    if (g_hud_flash_ticks.load(std::memory_order_relaxed) > 0) {
      g_hud_flash_ticks.fetch_sub(1, std::memory_order_relaxed);
    }

    if (g_test_replay_mode.load(std::memory_order_relaxed) &&
        !g_test_replay_started.load(std::memory_order_relaxed)) {
      static uint64_t s_title_ready_since_ms = 0;
      RexScreenWatcherStatus sw{};
      std::vector<RexCandidateButton> cands;
      rex_monitor::GetScreenWatcherState(sw, cands);
      if (sw.screen_id == SCREEN_TITLE && !cands.empty() && sw.motion_pct < 15.0f) {
        if (s_title_ready_since_ms == 0) {
          s_title_ready_since_ms = uint64_t(now_ms);
        } else if (uint64_t(now_ms) - s_title_ready_since_ms >= 400ull) {
          if (!g_test_replay_started.exchange(true, std::memory_order_relaxed)) {
            std::filesystem::path rpath = ResolveDefaultReplayPath();
            printf("[TEST-REPLAY] Title Screen detected (cand=%zu) -> starting replay: %s\n",
                   cands.size(), rpath.string().c_str());
            fflush(stdout);
            if (!StartInputReplay(rpath)) {
              TriggerTestReplayExit("replay file load failed", 1);
            }
          }
        }
      } else {
        s_title_ready_since_ms = 0;
      }
    }

    if (peggle2::cheats::IsAutomatedTestArmed() && ctx.r3.u32 == 0) {
      peggle2::cheats::TickAutomatedTestSuite(uint64_t(now_ms));
    }

    InputSample replay_sample{};
    if (TryStepInputReplay(replay_sample, uint64_t(now_ms))) {
      combined_buttons = replay_sample.buttons;
      if (ctx.r3.u32 == 0) {
        uint16_t test_btn = 0;
        if (peggle2::cheats::ConsumeTestSuitePadOverride(&test_btn)) {
          combined_buttons |= test_btn;
        }
      }
      combined_lt = replay_sample.lt;
      combined_rt = replay_sample.rt;
      combined_lx = replay_sample.lx;
      combined_ly = replay_sample.ly;
      combined_rx = replay_sample.rx;
      combined_ry = replay_sample.ry;
      g_mouse_direct_active.store(replay_sample.direct_active != 0, std::memory_order_relaxed);
      if (replay_sample.direct_active != 0) {
        g_mouse_target_angle.store(replay_sample.direct_angle, std::memory_order_relaxed);
      }
      g_wheel_delta.store(0, std::memory_order_relaxed);
      g_touch_dragging.store(false, std::memory_order_relaxed);
    } else {
      bool menu_open = g_menu_open.load(std::memory_order_relaxed);
#ifdef _WIN32
      HWND fg = GetForegroundWindow();
      DWORD proc_id = 0;
      if (fg) GetWindowThreadProcessId(fg, &proc_id);
      HWND app_hwnd = g_app_hwnd.load(std::memory_order_acquire);
      bool is_game_active =
          (proc_id == GetCurrentProcessId()) ||
          (app_hwnd && fg && (fg == app_hwnd || GetAncestor(fg, GA_ROOTOWNER) == app_hwnd));
      HWND vp_hwnd = (app_hwnd && IsWindow(app_hwnd)) ? app_hwnd : fg;
#elif defined(PEGGLE_HOST_KEY_TRACKER)
      bool is_game_active = g_host_keys.focused();
#else
      bool is_game_active = true;
#endif

      uint32_t existing_packet = 0;
      uint16_t existing_buttons = 0;
      uint8_t existing_lt = 0, existing_rt = 0;
      int16_t existing_lx = 0, existing_ly = 0, existing_rx = 0, existing_ry = 0;
      if (ctx.r3.u32 == 0) {
        existing_packet = REX_LOAD_U32(state_ptr);
        existing_buttons = REX_LOAD_U16(state_ptr + 4);
        existing_lt = REX_LOAD_U8(state_ptr + 6);
        existing_rt = REX_LOAD_U8(state_ptr + 7);
        existing_lx = static_cast<int16_t>(REX_LOAD_U16(state_ptr + 8));
        existing_ly = static_cast<int16_t>(REX_LOAD_U16(state_ptr + 10));
        existing_rx = static_cast<int16_t>(REX_LOAD_U16(state_ptr + 12));
        existing_ry = static_cast<int16_t>(REX_LOAD_U16(state_ptr + 14));
      }

      static bool s_controller_active = false;
      static bool s_manual_aim_override = false;
#ifdef _WIN32
      static POINT s_last_screen_cursor = {};
#elif defined(PEGGLE_HOST_KEY_TRACKER)
      static int s_last_client_x = 0, s_last_client_y = 0;
#endif
      static bool s_has_last_screen_cursor = false;
      struct ButtonHoldLatch {
        int ticks = 0;
        int64_t until_ms = 0;
        uint16_t mask = 0;

        void Trigger(uint16_t m, int64_t now_ms, int64_t duration_ms = 120) {
          mask = m;
          ticks = 3;
          const int64_t deadline = now_ms + duration_ms;
          if (deadline > until_ms) until_ms = deadline;
        }

        uint16_t Step(int64_t now_ms, bool active) {
          const bool tick_active = (ticks > 0);
          if (ticks > 0) --ticks;
          const bool time_active = (now_ms < until_ms);
          if (!tick_active && !time_active) {
            mask = 0;
            return 0;
          }
          return active ? mask : 0;
        }
      };
      static ButtonHoldLatch s_primary_latch;
      static ButtonHoldLatch s_secondary_latch;
      static ButtonHoldLatch s_start_latch;
      static ButtonHoldLatch s_mmb_latch;
      static uint16_t s_pulse_mask = 0;
      static int s_pulse_on = 0;
      static int s_menu_accum_x = 0;
      static int s_menu_accum_y = 0;
      static int64_t s_last_flick_ms = 0;
      static int64_t s_hover_stay_since_ms = 0;
      static float s_prev_hover_x = 0.0f, s_prev_hover_y = 0.0f;
      static uint16_t s_gp_nudge_mask = 0;
      static int s_gp_nudge_ticks = 0;
      static bool s_prev_primary_down = false;
      static bool s_prev_secondary_down = false;
      static float s_touch_start_u = 0.5f, s_touch_start_v = 0.5f;
      static bool s_touch_swiped = false;
      static bool s_touch_was_aim = false;
      static bool s_prev_menu_open = false;
      static int s_prev_input_style = -1;
      static uint16_t s_prev_kb_action_mask = 0;
      static uint16_t s_prev_pad_action_mask = 0;
      static bool s_ignore_esc_until_release = false;
      static float s_estimated_turret_angle = 0.0f;
      static uint64_t s_last_vis_seq = 0;
      static uint32_t s_last_est_brd = 0;
      static int64_t s_last_est_ms = 0;

      uint16_t mouse_buttons = 0;
      uint8_t mouse_lt = 0;
      int16_t mouse_stick_x = 0;
      bool direct_cursor_ok = false;
      int wheel = g_wheel_delta.exchange(0, std::memory_order_relaxed);
#ifdef PEGGLE_HOST_KEY_TRACKER
      wheel += g_host_keys.TakeWheel();
#endif

#ifdef _WIN32
      int swap_mode = g_opt_mouse_swap.load(std::memory_order_relaxed);
      bool swap_active = (swap_mode == kSwapAuto) ? (GetSystemMetrics(SM_SWAPBUTTON) != 0)
                                                  : (swap_mode == kSwapSwapped);
      int vk_primary = swap_active ? VK_RBUTTON : VK_LBUTTON;
      int vk_secondary = swap_active ? VK_LBUTTON : VK_RBUTTON;
#elif defined(PEGGLE_HOST_KEY_TRACKER)
      // No system-wide swap setting to query: X11/Wayland swap buttons before
      // SDL sees them, so Auto means "as reported".
      bool swap_active = (g_opt_mouse_swap.load(std::memory_order_relaxed) == kSwapSwapped);
      int vk_primary = swap_active ? VK_RBUTTON : VK_LBUTTON;
      int vk_secondary = swap_active ? VK_LBUTTON : VK_RBUTTON;
#endif

      if (std::abs(existing_lx) > 8000) {
        s_controller_active = true;
        s_manual_aim_override = true;
      }

      if (is_game_active) {
        int input_style = g_opt_input_style.load(std::memory_order_relaxed);
        int aim_mode_now = g_opt_mouse_aim.load(std::memory_order_relaxed);
        int menu_mode_now = g_opt_menu_mode.load(std::memory_order_relaxed);
        bool cursor_enabled = (input_style != kInputControllerOnly);

        if ((s_prev_menu_open && !menu_open) || s_prev_input_style != input_style) {
#if defined(_WIN32) || defined(PEGGLE_HOST_KEY_TRACKER)
          if (s_prev_menu_open && !menu_open && PeggleKeyDown(VK_ESCAPE)) {
            s_ignore_esc_until_release = true;
          }
#endif
          if (cursor_enabled) {
            s_controller_active = false;
            s_manual_aim_override = false;
          }
          s_has_last_screen_cursor = false;
          s_touch_was_aim = false;
          s_menu_accum_x = 0;
          s_menu_accum_y = 0;
          s_prev_input_style = input_style;
        }
        s_prev_menu_open = menu_open;
        if (menu_open) {
          s_prev_kb_action_mask = 0;
          s_prev_pad_action_mask = 0;
        }

        int dx_screen = 0;
        int dy_screen = 0;
        bool had_prev = false;
        bool cursor_moved = false;
        float norm_x = 0.5f, norm_y = 0.5f;
        bool cursor_in_vp = false;
        float cur_angle = 0.0f;

        bool raw_primary_down = false;
        bool raw_secondary_down = false;
        bool primary_pressed = false;
        bool primary_released = false;
        bool secondary_pressed = false;
        bool touch_quick_tap = false;

        const uint16_t corner_latch =
            g_ios_corner_latch_mask.exchange(0, std::memory_order_acq_rel);
        const uint16_t corner_held =
            !menu_open ? g_ios_corner_held_mask.load(std::memory_order_relaxed) : 0;
        if (!menu_open && (corner_latch & 0x1000)) {
          s_primary_latch.Trigger(0x1000, now_ms);
          rex_monitor::NotifyMenuActionInput(0x1000, uint64_t(now_ms));
        }
        if (!menu_open && (corner_latch & 0x2000)) {
          s_secondary_latch.Trigger(0x2000, now_ms);
          rex_monitor::NotifyMenuActionInput(0x2000, uint64_t(now_ms));
        }
        if (!menu_open && (corner_latch & 0x0010)) {
          s_start_latch.Trigger(0x0010, now_ms);
          rex_monitor::NotifyMenuActionInput(0x0010, uint64_t(now_ms));
        }
        mouse_buttons |= corner_held;

#ifdef _WIN32
        POINT cur_pt{};
        if (GetCursorPos(&cur_pt)) {
          dx_screen = s_has_last_screen_cursor ? (cur_pt.x - s_last_screen_cursor.x) : 0;
          dy_screen = s_has_last_screen_cursor ? (cur_pt.y - s_last_screen_cursor.y) : 0;
          cursor_moved = !s_has_last_screen_cursor || (dx_screen != 0 || dy_screen != 0);
          had_prev = s_has_last_screen_cursor;
          s_last_screen_cursor = cur_pt;
          s_has_last_screen_cursor = true;

          const bool raw_btn_any = !menu_open && cursor_enabled &&
                                   (((GetAsyncKeyState(vk_primary) & 0x8000) != 0) ||
                                    ((GetAsyncKeyState(vk_secondary) & 0x8000) != 0) ||
                                    (wheel != 0));
          if ((cursor_moved && !menu_open && cursor_enabled) || raw_btn_any) {
            s_controller_active = false;
            s_manual_aim_override = false;
          }

          RECT rc{};
          if (vp_hwnd && GetClientRect(vp_hwnd, &rc) && !menu_open) {
            POINT client_pt = cur_pt;
            ScreenToClient(vp_hwnd, &client_pt);
            float client_w = static_cast<float>(rc.right - rc.left);
            float client_h = static_cast<float>(rc.bottom - rc.top);
            bool in_window = (client_pt.x >= 0 && client_pt.x <= rc.right &&
                              client_pt.y >= 0 && client_pt.y <= rc.bottom);
            if (in_window && client_w > 100.0f && client_h > 100.0f) {
              ViewportRect vp = Compute16x9Viewport(client_w, client_h);
              float local_x = static_cast<float>(client_pt.x) - vp.x;
              float local_y = static_cast<float>(client_pt.y) - vp.y;
              norm_x = (vp.w > 1.0f) ? (local_x / vp.w) : -1.0f;
              norm_y = (vp.h > 1.0f) ? (local_y / vp.h) : -1.0f;
              cursor_in_vp = (norm_x >= 0.0f && norm_x <= 1.0f && norm_y >= 0.0f && norm_y <= 1.0f);
              cur_angle = ComputeBallisticAimAngle(norm_x, norm_y);
            }
          }
        }

        raw_primary_down = !menu_open && cursor_enabled && !s_controller_active &&
                           ((GetAsyncKeyState(vk_primary) & 0x8000) != 0);
        raw_secondary_down = !menu_open && cursor_enabled && !s_controller_active &&
                             ((GetAsyncKeyState(vk_secondary) & 0x8000) != 0);
        primary_pressed = raw_primary_down && !s_prev_primary_down;
        primary_released = !raw_primary_down && s_prev_primary_down;
        secondary_pressed = raw_secondary_down && !s_prev_secondary_down;
        s_prev_primary_down = raw_primary_down;
        s_prev_secondary_down = raw_secondary_down;
        g_input_debug_cursor_valid.store(cursor_in_vp && !menu_open, std::memory_order_relaxed);
        g_input_debug_cursor_nx.store(norm_x, std::memory_order_relaxed);
        g_input_debug_cursor_ny.store(norm_y, std::memory_order_relaxed);
        g_input_debug_primary_down.store(raw_primary_down, std::memory_order_relaxed);
#elif defined(PEGGLE_HOST_KEY_TRACKER)
        // Same as the Windows path, but SDL already reports the cursor in
        // client pixels, so no screen-to-client conversion.
        int client_x = 0, client_y = 0, client_wi = 0, client_hi = 0;
        if (g_host_keys.GetCursor(&client_x, &client_y, &client_wi, &client_hi)) {
          dx_screen = s_has_last_screen_cursor ? (client_x - s_last_client_x) : 0;
          dy_screen = s_has_last_screen_cursor ? (client_y - s_last_client_y) : 0;
          cursor_moved = !s_has_last_screen_cursor || (dx_screen != 0 || dy_screen != 0);
          had_prev = s_has_last_screen_cursor;
          s_last_client_x = client_x;
          s_last_client_y = client_y;
          s_has_last_screen_cursor = true;

          const bool raw_btn_any = !menu_open && cursor_enabled &&
                                   (PeggleKeyDown(vk_primary) || PeggleKeyDown(vk_secondary) ||
                                    (wheel != 0));
          if ((cursor_moved && !menu_open && cursor_enabled) || raw_btn_any) {
            s_controller_active = false;
            s_manual_aim_override = false;
          }

          if (!menu_open) {
            float client_w = static_cast<float>(client_wi);
            float client_h = static_cast<float>(client_hi);
            bool in_window = (client_x >= 0 && client_x <= client_wi &&
                              client_y >= 0 && client_y <= client_hi);
            if (in_window && client_w > 100.0f && client_h > 100.0f) {
              ViewportRect vp = Compute16x9Viewport(client_w, client_h);
              float local_x = static_cast<float>(client_x) - vp.x;
              float local_y = static_cast<float>(client_y) - vp.y;
              norm_x = (vp.w > 1.0f) ? (local_x / vp.w) : -1.0f;
              norm_y = (vp.h > 1.0f) ? (local_y / vp.h) : -1.0f;
              cursor_in_vp = (norm_x >= 0.0f && norm_x <= 1.0f && norm_y >= 0.0f && norm_y <= 1.0f);
              cur_angle = ComputeBallisticAimAngle(norm_x, norm_y);
            }
          }
        }

        raw_primary_down = !menu_open && cursor_enabled && !s_controller_active &&
                           PeggleKeyDown(vk_primary);
        raw_secondary_down = !menu_open && cursor_enabled && !s_controller_active &&
                             PeggleKeyDown(vk_secondary);
        primary_pressed = raw_primary_down && !s_prev_primary_down;
        primary_released = !raw_primary_down && s_prev_primary_down;
        secondary_pressed = raw_secondary_down && !s_prev_secondary_down;
        s_prev_primary_down = raw_primary_down;
        s_prev_secondary_down = raw_secondary_down;
        g_input_debug_cursor_valid.store(cursor_in_vp && !menu_open, std::memory_order_relaxed);
        g_input_debug_cursor_nx.store(norm_x, std::memory_order_relaxed);
        g_input_debug_cursor_ny.store(norm_y, std::memory_order_relaxed);
        g_input_debug_primary_down.store(raw_primary_down, std::memory_order_relaxed);
#elif REX_PLATFORM_IOS
        RexIosTouchSnapshot ts = rex_ios_consume_touch_for_guest();
        norm_x = ts.u;
        norm_y = ts.v;
        cursor_in_vp = ts.in_viewport;
        if (cursor_in_vp) {
          cur_angle = ComputeBallisticAimAngle(norm_x, norm_y);
          if ((ts.down || ts.pressed || ts.released) && !menu_open && cursor_enabled) {
            s_controller_active = false;
            s_manual_aim_override = false;
          }
        }
        raw_primary_down = !menu_open && cursor_enabled && !s_controller_active && ts.down;
        primary_pressed = !menu_open && cursor_enabled && !s_controller_active && ts.pressed;
        primary_released = !menu_open && cursor_enabled && !s_controller_active && ts.released;
        touch_quick_tap = !menu_open && cursor_enabled && !s_controller_active && ts.quick_tap;
        s_prev_primary_down = raw_primary_down;
#endif

        bool slingshot_active =
            (aim_mode_now == kAimTouchSlingshot) || (input_style == kInputMobileTouch);
        if (cursor_in_vp && !menu_open) {
          const bool in_hud_toggle =
              PointInMobileExcludeRect(g_ios_hud_toggle_rect, norm_x, norm_y) ||
              (slingshot_active && norm_x < 0.14f && norm_y < 0.12f);
          const bool in_corner_strip =
              PointInMobileExcludeRect(g_ios_corner_strip_rect, norm_x, norm_y);
          if (in_hud_toggle || in_corner_strip) {
            raw_primary_down = false;
            primary_pressed = false;
            primary_released = false;
            touch_quick_tap = false;
            cursor_in_vp = false;
          }
        }

        static int64_t s_last_pointer_activity_ms = 0;
        if (cursor_enabled && !menu_open && !s_controller_active &&
            (cursor_moved || raw_primary_down || primary_pressed || primary_released ||
             raw_secondary_down || wheel != 0)) {
          s_last_pointer_activity_ms = now_ms;
        }
        const bool show_colliders =
            (g_opt_ui_colliders.load(std::memory_order_relaxed) == kCollidersOn);
        const bool sw_needed_gameplay =
            show_colliders ||
            (cursor_enabled && !s_controller_active && !menu_open &&
             (aim_mode_now == kAimStickServo || aim_mode_now == kAimMouseDelta) &&
             (now_ms - s_last_pointer_activity_ms) < 500);
        const bool sw_needed_menu =
            show_colliders || g_test_replay_mode.load(std::memory_order_relaxed) ||
            (cursor_enabled && !s_controller_active && !menu_open);
        rex::ui::Presenter::SetScreenWatcherPaused(
            (!REX_PLATFORM_IOS && rex::ui::Presenter::IsBypassXenosPm4()) ||
            (in_gameplay ? !sw_needed_gameplay : !sw_needed_menu));

        g_hud_cursor_nx.store(norm_x, std::memory_order_relaxed);
        g_hud_cursor_ny.store(norm_y, std::memory_order_relaxed);
        g_hud_cursor_valid.store(cursor_in_vp && !menu_open, std::memory_order_relaxed);
        if (cursor_in_vp && !menu_open) {
          rex_monitor::UpdateCursorSample(norm_x, norm_y);
        }

        bool touch_dragging_now = false;
        if (cursor_enabled && cursor_in_vp && !menu_open && !s_controller_active) {
          if (in_gameplay) {
            int gz = HitTestGameplayZones(norm_x, norm_y);
            bool cursor_over_hud_btn = (gz == 0 || gz == 1);
            g_telemetry_hover_id.store(gz >= 0 ? kGameplayZones[gz].id : "none",
                                       std::memory_order_relaxed);

            bool ball_in_flight = false;
            uint32_t brd = g_last_board_obj.load(std::memory_order_relaxed);
            if (brd >= 0x40000000u && brd < 0x7FFF0000u) {
              uint32_t b_beg = REX_LOAD_U32(brd + 132);
              uint32_t b_end = REX_LOAD_U32(brd + 136);
              ball_in_flight = (b_beg >= 0x40000000u && b_end > b_beg);
            }
            if (brd != s_last_est_brd) {
              s_last_est_brd = brd;
              s_estimated_turret_angle = 0.0f;
              s_last_est_ms = now_ms;
            }
            const float est_dt_sec =
                (s_last_est_ms > 0 && now_ms > s_last_est_ms)
                    ? std::clamp(float(now_ms - s_last_est_ms) * 0.001f, 0.0f, 0.05f)
                    : (1.0f / 60.0f);
            s_last_est_ms = now_ms;

            rex::ui::Presenter::VisualTurretSample vis_sample{};
            if (rex::ui::Presenter::GetLatestVisualTurretSample(vis_sample, s_last_vis_seq) &&
                vis_sample.dot_count >= 4) {
              s_last_vis_seq = vis_sample.sequence;
              s_estimated_turret_angle = vis_sample.angle_rad;
            } else {
              const int64_t aim_age_ms =
                  now_ms - g_last_aim_update_ms.load(std::memory_order_relaxed);
              if (aim_age_ms >= 0 && aim_age_ms <= 50) {
                s_estimated_turret_angle =
                    g_real_guest_turret_angle.load(std::memory_order_relaxed);
              } else if (s_prev_written_lx != 0) {
                const float abs_lx = float(std::abs(int(s_prev_written_lx)));
                float eff = (std::max)(0.0f, (abs_lx - 7849.0f) / (32767.0f - 7849.0f));
                if (s_prev_written_lx < 0) eff = -eff;
                if (s_prev_written_lt > 128) eff *= 0.15f;
                constexpr float kStickRateRadPerSec = 1.65f;
                s_estimated_turret_angle = std::clamp(
                    s_estimated_turret_angle + eff * kStickRateRadPerSec * est_dt_sec, -1.28f,
                    1.28f);
              }
            }

            if (ball_in_flight && raw_primary_down && gz == 2) {
              mouse_buttons |= 0x8000;  // Y fast-forward while holding playfield
              g_hud_flash_zone.store(2, std::memory_order_relaxed);
              g_hud_flash_ticks.store(2, std::memory_order_relaxed);
            }

            if (!cursor_over_hud_btn || s_touch_was_aim) {
              if (aim_mode_now == kAimTouchSlingshot ||
                  (aim_mode_now == kAimGuestTurretLock && slingshot_active)) {
                if (raw_primary_down) {
                  g_mouse_target_angle.store(cur_angle, std::memory_order_relaxed);
                  direct_cursor_ok = true;
                  ComputeDeadzoneCompensatedStick(cur_angle - s_estimated_turret_angle,
                                                  mouse_stick_x, mouse_lt);
                }
              } else if (aim_mode_now == kAimGuestTurretLock) {
                if (wheel != 0) {
                  mouse_lt = 255;
                  mouse_stick_x = (wheel > 0) ? 16000 : -16000;
                  s_manual_aim_override = true;
                } else if (!s_manual_aim_override) {
                  g_mouse_target_angle.store(cur_angle, std::memory_order_relaxed);
                  direct_cursor_ok = true;
                  ComputeDeadzoneCompensatedStick(cur_angle - s_estimated_turret_angle,
                                                  mouse_stick_x, mouse_lt);
                }
              } else if (aim_mode_now == kAimStickServo) {
                ComputeDeadzoneCompensatedStick(cur_angle - s_estimated_turret_angle,
                                                mouse_stick_x, mouse_lt);
              } else {
                if (wheel != 0) {
                  s_gp_nudge_mask = (wheel > 0) ? 0x0008 : 0x0004;
                  s_gp_nudge_ticks = 2;
                }
                if (had_prev && dx_screen != 0) {
                  float s = (dx_screen > 0) ? 1.0f : -1.0f;
                  int abs_dx = std::abs(dx_screen);
                  mouse_lt = (abs_dx <= 3) ? 255 : 0;
                  float mag = (abs_dx <= 3) ? (9000.0f + float(abs_dx) * 4000.0f)
                                            : (10000.0f + float(abs_dx) * 1800.0f);
                  mouse_stick_x = static_cast<int16_t>(std::clamp(s * mag, -32768.0f, 32767.0f));
                }
              }
            }

            if (slingshot_active) {
              touch_dragging_now = raw_primary_down;
              if (primary_pressed) {
                s_touch_was_aim = !cursor_over_hud_btn;
              }
              if (touch_quick_tap) {
                s_primary_latch.Trigger(0x1000, now_ms);
                s_touch_was_aim = false;
              } else if (primary_released) {
                if (s_touch_was_aim || gz == 2) {
                  s_primary_latch.Trigger(0x1000, now_ms);
                } else if (cursor_over_hud_btn && gz >= 0) {
                  s_primary_latch.Trigger(kGameplayZones[gz].button_mask, now_ms);
                  if (gz == 1) rex_monitor::NotifyMenuActionInput(0x0010, uint64_t(now_ms));
                  g_hud_flash_zone.store(gz, std::memory_order_relaxed);
                  g_hud_flash_ticks.store(8, std::memory_order_relaxed);
                }
                s_touch_was_aim = false;
              }
            } else if (primary_pressed && gz >= 0 && (!ball_in_flight || cursor_over_hud_btn)) {
              s_primary_latch.Trigger(kGameplayZones[gz].button_mask, now_ms);
              if (gz == 1) rex_monitor::NotifyMenuActionInput(0x0010, uint64_t(now_ms));
              g_hud_flash_zone.store(gz, std::memory_order_relaxed);
              g_hud_flash_ticks.store(8, std::memory_order_relaxed);
            }
          } else {
            s_estimated_turret_angle = 0.0f;
            s_last_est_brd = 0;
            s_last_est_ms = now_ms;
            // Engine-Monitored Menu Mode: Zero hardcoded screen assumptions.
            if (std::hypot(norm_x - s_prev_hover_x, norm_y - s_prev_hover_y) > 0.01f) {
              s_hover_stay_since_ms = now_ms;
              s_prev_hover_x = norm_x;
              s_prev_hover_y = norm_y;
            }

            bool click_trigger = false;
            if (slingshot_active) {
              touch_dragging_now = raw_primary_down;
              if (primary_pressed) {
                s_touch_start_u = norm_x;
                s_touch_start_v = norm_y;
                s_touch_swiped = false;
              }
              if (raw_primary_down && !s_touch_swiped) {
                float du = norm_x - s_touch_start_u;
                float dv = norm_y - s_touch_start_v;
                if (std::fabs(du) > 0.08f && std::fabs(du) >= std::fabs(dv)) {
                  s_touch_swiped = true;
                  s_pulse_mask = (du < 0.0f) ? 0x0008 : 0x0004;
                  s_pulse_on = 3;
                } else if (std::fabs(dv) > 0.08f) {
                  s_touch_swiped = true;
                  s_pulse_mask = (dv < 0.0f) ? 0x0002 : 0x0001;
                  s_pulse_on = 3;
                }
              }
              if (touch_quick_tap) {
                s_touch_swiped = false;
                click_trigger = true;
              } else if (primary_released && !s_touch_swiped) {
                click_trigger = true;
              }
            } else {
              click_trigger = primary_pressed;
            }

            if (menu_mode_now == kMenuWheelFlickClick) {
              if (wheel != 0) {
                s_pulse_mask = (wheel > 0) ? 0x0001 : 0x0002;
                s_pulse_on = 3;
              } else if (had_prev) {
                s_menu_accum_x += dx_screen;
                s_menu_accum_y += dy_screen;
                if ((now_ms - s_last_flick_ms) >= 140) {
                  uint16_t fm = 0;
                  if (std::abs(s_menu_accum_x) >= 90 &&
                      std::abs(s_menu_accum_x) >= std::abs(s_menu_accum_y)) {
                    fm = (s_menu_accum_x > 0) ? 0x0008 : 0x0004;
                  } else if (std::abs(s_menu_accum_y) >= 90) {
                    fm = (s_menu_accum_y > 0) ? 0x0002 : 0x0001;
                  }
                  if (fm) {
                    s_pulse_mask = fm;
                    s_pulse_on = 3;
                    s_last_flick_ms = now_ms;
                    s_menu_accum_x = 0;
                    s_menu_accum_y = 0;
                  }
                }
              }
            }
            bool allow_hover_servo = false;
            if (menu_mode_now != kMenuWheelFlickClick && !slingshot_active) {
              if (menu_mode_now == kMenuDirectHover) {
                allow_hover_servo = true;
              } else if (menu_mode_now == kMenuHoverDebounced) {
                allow_hover_servo = (now_ms - s_hover_stay_since_ms) >= 90;
              }
            }
            const bool is_touch_tap =
#if REX_PLATFORM_IOS
                touch_quick_tap;
#else
                slingshot_active;
#endif
            RexMonitorServoOutput srv = rex_monitor::StepMenuFocusServo(
                norm_x, norm_y, allow_hover_servo, click_trigger, is_touch_tap,
                uint64_t(now_ms));
            g_telemetry_hover_id.store(
                srv.has_target ? (srv.aligned ? "AlignedBtn" : "MenuBtn")
                               : (menu_mode_now == kMenuWheelFlickClick ? "Wheel/Flick" : "None"),
                std::memory_order_relaxed);
            if (srv.suppress_navigation) s_pulse_on = 0;
            if (srv.buttons_or_mask & 0x000F) {
              s_pulse_mask = srv.buttons_or_mask & 0x000F;
              s_pulse_on = 3;  // 3-frame pulse per 0.1s tick
            }
            if (srv.buttons_or_mask & (0x1000 | 0x8000 | 0x0200)) {
              s_pulse_on = 0;
              s_primary_latch.Trigger(srv.buttons_or_mask & (0x1000 | 0x8000 | 0x0200), now_ms);
            }
            if (srv.buttons_or_mask & 0x2000) {
              s_pulse_on = 0;
              s_secondary_latch.Trigger(0x2000, now_ms);
            }
          }

          // Right-click triggers Master Power (X) ONLY during active gameplay; never B (Back) in menus.
          if (secondary_pressed && in_gameplay) {
            s_secondary_latch.Trigger(0x4000, now_ms);
          }
#if defined(_WIN32) || defined(PEGGLE_HOST_KEY_TRACKER)
          if (PeggleKeyDown(VK_MBUTTON)) s_mmb_latch.Trigger(0x8000, now_ms);
          if (in_gameplay && PeggleKeyDown(VK_XBUTTON1)) mouse_buttons |= 0x2000;
#endif
        } else {
          g_telemetry_hover_id.store("none", std::memory_order_relaxed);
        }

        g_touch_dragging.store(touch_dragging_now, std::memory_order_relaxed);
        if (s_gp_nudge_ticks > 0) {
          --s_gp_nudge_ticks;
          if (!menu_open) mouse_buttons |= s_gp_nudge_mask;
        }
        if (s_pulse_on > 0) {
          --s_pulse_on;
          if (!menu_open) mouse_buttons |= s_pulse_mask;
        }
        mouse_buttons |= s_primary_latch.Step(now_ms, !menu_open);
        mouse_buttons |= s_secondary_latch.Step(now_ms, !menu_open);
        mouse_buttons |= s_start_latch.Step(now_ms, !menu_open);
        if (s_mmb_latch.Step(now_ms, !menu_open)) {
          mouse_buttons |= in_gameplay ? (0x8000 | 0x2000) : 0x8000;
        }

        if (!menu_open) {
          uint16_t kb_action_mask = 0;
#if defined(_WIN32) || defined(PEGGLE_HOST_KEY_TRACKER)
          if (PeggleKeyDown('A') || PeggleKeyDown(VK_LEFT)) {
            mouse_buttons |= 0x0004;
            mouse_stick_x = -30000;
            s_controller_active = false;
            s_manual_aim_override = true;
            direct_cursor_ok = false;
          }
          if (PeggleKeyDown('D') || PeggleKeyDown(VK_RIGHT)) {
            mouse_buttons |= 0x0008;
            mouse_stick_x = 30000;
            s_controller_active = false;
            s_manual_aim_override = true;
            direct_cursor_ok = false;
          }
          if (PeggleKeyDown('W') || PeggleKeyDown(VK_UP)) {
            mouse_buttons |= 0x0001;
          }
          if (PeggleKeyDown('S') || PeggleKeyDown(VK_DOWN)) {
            mouse_buttons |= 0x0002;
          }
          const bool esc_down_raw = PeggleKeyDown(VK_ESCAPE);
          if (!esc_down_raw) s_ignore_esc_until_release = false;
          const bool esc_active = esc_down_raw && !s_ignore_esc_until_release;

          if (PeggleKeyDown(VK_SPACE) || PeggleKeyDown(VK_RETURN)) {
            mouse_buttons |= 0x1000;
            kb_action_mask |= 0x1000;
          }
          if (PeggleKeyDown('E') || PeggleKeyDown('Q')) {
            mouse_buttons |= 0x4000;
          }
          if (PeggleKeyDown(VK_LSHIFT) || PeggleKeyDown(VK_SHIFT)) {
            mouse_lt = 255;
          }
          if (PeggleKeyDown('F')) {
            mouse_buttons |= 0x8000;
            kb_action_mask |= 0x8000;
          }
          if (esc_active) {
            const RexScreenId sw_cur = rex_monitor::GetCurrentScreenId();
            const uint16_t esc_bit =
                (in_gameplay || sw_cur == SCREEN_GAMEPLAY || sw_cur == SCREEN_PAUSE_MENU ||
                 sw_cur == SCREEN_TITLE || sw_cur == SCREEN_BOOT)
                    ? 0x0010
                    : 0x2000;
            mouse_buttons |= esc_bit;
            kb_action_mask |= esc_bit;
          }
          if (PeggleKeyDown(VK_BACK) || PeggleKeyDown(VK_TAB)) {
            mouse_buttons |= 0x2000;
            kb_action_mask |= 0x2000;
          }
#endif

          const uint16_t kb_edge =
              kb_action_mask & static_cast<uint16_t>(~s_prev_kb_action_mask);
          s_prev_kb_action_mask = kb_action_mask;
          const uint16_t pad_action = existing_buttons & 0xB010;
          const uint16_t pad_edge =
              pad_action & static_cast<uint16_t>(~s_prev_pad_action_mask);
          s_prev_pad_action_mask = pad_action;
          if ((kb_edge | pad_edge) != 0) {
            rex_monitor::NotifyMenuActionInput(kb_edge | pad_edge, uint64_t(now_ms));
          }
        }
      } else {
        rex::ui::Presenter::SetScreenWatcherPaused(
            (!REX_PLATFORM_IOS && rex::ui::Presenter::IsBypassXenosPm4()) ||
            ((g_opt_ui_colliders.load(std::memory_order_relaxed) != kCollidersOn) &&
             !g_test_replay_mode.load(std::memory_order_relaxed)));
        g_hud_cursor_valid.store(false, std::memory_order_relaxed);
        g_touch_dragging.store(false, std::memory_order_relaxed);
        s_has_last_screen_cursor = false;
        s_prev_primary_down = false;
        s_prev_secondary_down = false;
        s_prev_kb_action_mask = 0;
        s_prev_pad_action_mask = 0;
        s_pulse_on = 0;
        g_telemetry_hover_id.store("none", std::memory_order_relaxed);
      }

      g_mouse_direct_active.store(direct_cursor_ok, std::memory_order_relaxed);
      combined_buttons = existing_buttons | mouse_buttons;
      if (ctx.r3.u32 == 0) {
        uint16_t test_btn = 0;
        if (peggle2::cheats::ConsumeTestSuitePadOverride(&test_btn)) {
          combined_buttons |= test_btn;
        }
      }
      g_input_debug_game_active.store(is_game_active, std::memory_order_relaxed);
      g_input_debug_ctrl_active.store(s_controller_active, std::memory_order_relaxed);
      g_input_debug_buttons.store(combined_buttons, std::memory_order_relaxed);
      combined_lt = (std::max)(existing_lt, mouse_lt);
      combined_rt = existing_rt;
      combined_lx = (!s_controller_active && mouse_stick_x != 0) ? mouse_stick_x : existing_lx;
      combined_ly = existing_ly;
      if (in_gameplay) {
        if (mouse_buttons & 0x0001) combined_ly = 30000;
        else if (mouse_buttons & 0x0002) combined_ly = -30000;
      }
      combined_rx = existing_rx;
      combined_ry = existing_ry;

      if (menu_open && is_game_active) {
        if (ctx.r3.u32 == 0) {
          static uint16_t s_prev_menu_pad = 0;
          const uint16_t cur_menu_pad = existing_buttons & 0x300F;
          const uint16_t pad_edge = cur_menu_pad & static_cast<uint16_t>(~s_prev_menu_pad);
          s_prev_menu_pad = cur_menu_pad;
          if (pad_edge & 0x0001) StepActiveMenuSelection(-1);
          if (pad_edge & 0x0002) StepActiveMenuSelection(1);
          if (pad_edge & 0x0004) StepActiveMenuItem(-1);
          if (pad_edge & (0x0008 | 0x1000)) StepActiveMenuItem(1);
          if (pad_edge & 0x2000) HandleMenuBack();
        }
        combined_buttons = 0;
        combined_lt = 0;
        combined_rt = 0;
        combined_lx = 0;
        combined_ly = 0;
        combined_rx = 0;
        combined_ry = 0;
      }

      if (existing_packet > s_virtual_packet) s_virtual_packet = existing_packet;
      if (g_rec_active.load(std::memory_order_relaxed)) {
        InputSample rec_sample{};
        rec_sample.buttons = combined_buttons;
        rec_sample.lt = combined_lt;
        rec_sample.rt = combined_rt;
        rec_sample.lx = combined_lx;
        rec_sample.ly = combined_ly;
        rec_sample.rx = combined_rx;
        rec_sample.ry = combined_ry;
        rec_sample.direct_active = direct_cursor_ok ? 1 : 0;
        rec_sample.direct_angle = direct_cursor_ok ? g_mouse_target_angle.load(std::memory_order_relaxed) : 0.0f;
        RecordInputSample(rec_sample);
      }
    }

    uint16_t any_dpad = combined_buttons & 0x000F;
    if ((any_dpad & static_cast<uint16_t>(~s_prev_any_dpad)) != 0) {
      rex_monitor::NotifyHostDpadSent(any_dpad);
    }
    s_prev_any_dpad = any_dpad;

    if (combined_buttons != s_prev_written_buttons || combined_lt != s_prev_written_lt ||
        combined_rt != s_prev_written_rt || combined_lx != s_prev_written_lx ||
        combined_ly != s_prev_written_ly || combined_rx != s_prev_written_rx ||
        combined_ry != s_prev_written_ry) {
      ++s_virtual_packet;
    }
    s_prev_written_buttons = combined_buttons;
    s_prev_written_lt = combined_lt;
    s_prev_written_rt = combined_rt;
    s_prev_written_lx = combined_lx;
    s_prev_written_ly = combined_ly;
    s_prev_written_rx = combined_rx;
    s_prev_written_ry = combined_ry;

    REX_STORE_U32(state_ptr, s_virtual_packet);
    REX_STORE_U16(state_ptr + 4, combined_buttons);
    REX_STORE_U8(state_ptr + 6, combined_lt);
    REX_STORE_U8(state_ptr + 7, combined_rt);
    REX_STORE_U16(state_ptr + 8, static_cast<uint16_t>(combined_lx));
    REX_STORE_U16(state_ptr + 10, static_cast<uint16_t>(combined_ly));
    REX_STORE_U16(state_ptr + 12, static_cast<uint16_t>(combined_rx));
    REX_STORE_U16(state_ptr + 14, static_cast<uint16_t>(combined_ry));

    g_telemetry_stick_lx.store(combined_lx, std::memory_order_relaxed);
    g_telemetry_buttons.store(combined_buttons, std::memory_order_relaxed);
    ctx.r3.u64 = 0;
  }
}

REX_DEFINE_APP(peggle2, Peggle2App::Create)
