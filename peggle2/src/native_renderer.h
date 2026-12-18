#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <rex/platform.h>

struct PPCContext;

namespace peggle2::native_renderer {

enum RendererModeOption {
  kRendererNative = 0,
  kRendererXenos = 1,
  kRendererCount = 2,
};

// Global desktop control knobs (synced from main.cpp F1 Settings / F5 / CLI / INI).
void SetRendererMode(int mode) noexcept;
int GetRendererMode() noexcept;
bool IsNativeRendererActive() noexcept;
float TextureCpuMs() noexcept;

void SetResolutionScaleOption(int res_opt) noexcept;
void SetWindowPhysicalSize(uint32_t width, uint32_t height) noexcept;
void SetTexUpscaleOption(int tex_opt, float fsr_sharp_stops) noexcept;

void NotifyNativeRendererToggle() noexcept;
void OnGuestDeviceSwap(PPCContext& ctx, uint8_t* base);
void ShutdownGlobalNativeRenderer() noexcept;
void TriggerNativeDiagOneShot() noexcept;

#if REX_PLATFORM_IOS
void ExpandHdAtlas(const uint8_t* data, uint32_t width, uint32_t height, std::vector<uint8_t>& rgba);
#else
bool CopyLatestFrameRgba8(uint64_t& in_out_seq, uint32_t& out_w, uint32_t& out_h,
                          std::vector<uint8_t>& out_rgba8);
#endif

}  // namespace peggle2::native_renderer
