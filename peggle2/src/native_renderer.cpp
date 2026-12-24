#include "native_renderer.h"
#include "native_renderer_internal.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/presenter.h>

#include "hd_texture_pack.h"
#include "rex_engine_monitor.h"

extern "C" uint32_t GetActiveTargetFps();
static std::atomic<unsigned> s_submitted_ui_draws{0};
extern "C" unsigned TakeNativeUiDrawCount() {
  return s_submitted_ui_draws.exchange(0, std::memory_order_relaxed);
}

namespace peggle2::native_renderer {

namespace {

std::atomic<int> g_renderer_mode{kRendererNative};
std::atomic<int> g_res_scale_opt{3};          // 3 = 720p (matches ResScaleOption::kRes720p)
std::atomic<int> g_tex_upscale_opt{2};        // 2 = FSR 1.0
std::atomic<float> g_fsr_sharp_stops{0.20f};
std::atomic<uint32_t> g_window_phys_w{1280};
std::atomic<uint32_t> g_window_phys_h{720};

inline bool IsTexDiagEnabled() noexcept {
#if REX_PLATFORM_IOS
  return false;
#else
  static const bool s_on = []() noexcept -> bool {
#ifdef _WIN32
    char* buf = nullptr;
    size_t sz = 0;
    bool on = false;
    if (_dupenv_s(&buf, &sz, "PEGGLE_NATIVE_DIAG") == 0 && buf && buf[0] == '1') {
      on = true;
    }
    if (buf) std::free(buf);
    return on;
#else
    const char* v = std::getenv("PEGGLE_NATIVE_DIAG");
    return v && v[0] == '1';
#endif
  }();
  return s_on;
#endif
}

}  // namespace

void SetRendererMode(int mode) noexcept {
  const int clamped = (mode == kRendererXenos) ? kRendererXenos : kRendererNative;
  g_renderer_mode.store(clamped, std::memory_order_release);
}

int GetRendererMode() noexcept {
  return g_renderer_mode.load(std::memory_order_acquire);
}

bool IsNativeRendererActive() noexcept {
  return g_renderer_mode.load(std::memory_order_acquire) == kRendererNative;
}

void SetResolutionScaleOption(int res_opt) noexcept {
  g_res_scale_opt.store(std::clamp(res_opt, 0, 7), std::memory_order_release);
}

void SetWindowPhysicalSize(uint32_t width, uint32_t height) noexcept {
  if (width > 0 && height > 0) {
    g_window_phys_w.store(width, std::memory_order_relaxed);
    g_window_phys_h.store(height, std::memory_order_relaxed);
  }
}

void SetTexUpscaleOption(int tex_opt, float fsr_sharp_stops) noexcept {
  g_tex_upscale_opt.store(std::clamp(tex_opt, 0, 3), std::memory_order_release);
  g_fsr_sharp_stops.store(std::clamp(fsr_sharp_stops, 0.0f, 2.0f), std::memory_order_release);
}

#if !REX_PLATFORM_IOS
bool CopyLatestFrameRgba8(uint64_t& in_out_seq, uint32_t& out_w, uint32_t& out_h,
                          std::vector<uint8_t>& out_rgba8) {
  return detail::GetGlobalRenderer().CopyLatestFrameRgba8(in_out_seq, out_w, out_h, out_rgba8);
}
#endif

static std::atomic<float> texture_cpu_ms{0};
static thread_local uint64_t texture_ns = 0;
float TextureCpuMs() noexcept { return texture_cpu_ms.load(std::memory_order_relaxed); }

namespace detail {

namespace {

uint64_t NowNs() noexcept {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

uint64_t NowMs() noexcept {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

inline uint32_t AlignUpU32(uint32_t v, uint32_t align) noexcept {
  return (v + align - 1u) & ~(align - 1u);
}

constexpr uint32_t Swap32(uint32_t v) noexcept {
  return (v << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
}

inline uint16_t LoadLe16Local(const uint8_t* p) noexcept {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline const uint8_t* GuestGpuPhysicalLocal(const uint8_t* base, uint32_t gpu_addr,
                                            uint32_t* out_phys = nullptr) noexcept {
  if (!base || gpu_addr == 0u) return nullptr;
  const uint32_t phys_bias = (gpu_addr >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t phys = ((gpu_addr & 0x1FFFFFFFu) + phys_bias) & 0x1FFFFFFFu;
  if (out_phys) *out_phys = phys;
  if (auto* rt = rex::Runtime::instance()) {
    if (auto* ks = rt->kernel_state()) {
      if (auto* mem = ks->memory()) {
        if (const uint8_t* host = mem->TranslatePhysical(phys)) {
          return host;
        }
      }
    }
  }
  return base + 0x100000000ull + phys;
}

// Exact Xbox 360 / Xenos 2D macro+micro tile byte offset.
inline size_t GetTiledByteOffset2D(uint32_t x, uint32_t y, uint32_t pitch_blocks,
                                   uint32_t bpb_log2) noexcept {
  const uint32_t pitch = AlignUpU32(pitch_blocks, 32u);
  const uint32_t macro = ((x >> 5) + (y >> 5) * (pitch >> 5)) << (bpb_log2 + 7u);
  const uint32_t micro = ((x & 7u) + ((y & 0xEu) << 2)) << bpb_log2;
  const uint32_t offset = macro + ((micro & ~0xFu) << 1) + (micro & 0xFu) + ((y & 1u) << 4);
  return static_cast<size_t>(((offset & ~0x1FFu) << 3) + ((y & 16u) << 7) +
                             ((offset & 0x1C0u) << 2) +
                             (((((y & 8u) >> 2) + (x >> 3)) & 3u) << 6) + (offset & 0x3Fu));
}

inline uint32_t ApplyEndian32(const uint8_t* p, uint32_t endian) noexcept {
  const uint32_t raw_le = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                          (static_cast<uint32_t>(p[2]) << 16) |
                          (static_cast<uint32_t>(p[3]) << 24);
  switch (endian) {
    case 1u:
      return ((raw_le & 0x00FF00FFu) << 8) | ((raw_le & 0xFF00FF00u) >> 8);
    case 2u:
      return Swap32(raw_le);
    case 3u:
      return (raw_le >> 16) | (raw_le << 16);
    default:
      return raw_le;
  }
}

inline uint32_t ApplyEndian16(const uint8_t* p, uint32_t endian) noexcept {
  const uint16_t raw_le = static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
  return (endian == 1u || endian == 2u) ? static_cast<uint16_t>((raw_le >> 8) | (raw_le << 8))
                                        : raw_le;
}

inline void SwapBlock8in16(const uint8_t* src, uint8_t* dst, uint32_t block_bytes,
                           uint32_t endian) noexcept {
  if (endian == 0u) {
    std::memcpy(dst, src, block_bytes);
    return;
  }
  if (endian == 2u) {
    for (uint32_t k = 0; k < block_bytes; k += 4u) {
      dst[k + 0u] = src[k + 3u];
      dst[k + 1u] = src[k + 2u];
      dst[k + 2u] = src[k + 1u];
      dst[k + 3u] = src[k + 0u];
    }
    return;
  }
  if (endian == 3u) {
    for (uint32_t k = 0; k < block_bytes; ++k) dst[k] = src[k ^ 2u];
    return;
  }
  for (uint32_t k = 0; k < block_bytes; k += 2u) {
    dst[k + 0u] = src[k + 1u];
    dst[k + 1u] = src[k + 0u];
  }
}

inline void ApplySwizzle(uint8_t in_rgba[4], uint32_t swizzle, uint8_t out[4]) noexcept {
  const uint32_t s[4] = {
      (swizzle >> 0) & 7u,
      (swizzle >> 3) & 7u,
      (swizzle >> 6) & 7u,
      (swizzle >> 9) & 7u,
  };
  for (int i = 0; i < 4; ++i) {
    switch (s[i]) {
      case 0u: out[i] = in_rgba[0]; break;
      case 1u: out[i] = in_rgba[1]; break;
      case 2u: out[i] = in_rgba[2]; break;
      case 3u: out[i] = in_rgba[3]; break;
      case 4u: out[i] = 0u; break;
      case 5u: out[i] = 255u; break;
      default: out[i] = in_rgba[i]; break;
    }
  }
}

inline uint32_t CanonicalTextureFormat(uint32_t fmt) noexcept {
  switch (fmt) {
    case 2u:
    case 8u:
    case 9u:
      return 2u;   // k_8 / k_8_A / k_8_B
    case 3u:
      return 3u;   // k_1_5_5_5
    case 4u:
      return 4u;   // k_5_6_5
    case 15u:
      return 15u;  // k_4_4_4_4
    case 10u:
      return 10u;  // k_8_8
    case 6u:
    case 14u:
    case 50u:
    case 62u:
      return 6u;   // k_8_8_8_8
    case 7u:
    case 54u:
      return 7u;   // k_2_10_10_10
    case 11u:
      return 11u;  // k_Cr_Y1_Cb_Y0_REP
    case 12u:
      return 12u;  // k_Y1_Cr_Y0_Cb_REP
    case 18u:
    case 51u:
      return 18u;  // k_DXT1
    case 19u:
    case 52u:
      return 19u;  // k_DXT2_3
    case 20u:
    case 53u:
      return 20u;  // k_DXT4_5
    case 26u:
      return 26u;  // k_16_16_16_16
    case 32u:
      return 32u;  // k_16_16_16_16_FLOAT
    case 49u:
      return 49u;  // k_DXN
    case 58u:
    case 61u:
      return 58u;  // k_DXT3A
    case 59u:
      return 59u;  // k_DXT5A
    case 60u:
      return 60u;  // k_CTX1
    default:
      return 0xFFFFFFFFu;
  }
}

inline float HalfToFloatLocal(uint16_t h) noexcept {
  const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
  const uint32_t exp = (h >> 10) & 0x1Fu;
  const uint32_t mant = h & 0x03FFu;
  uint32_t bits = 0;
  if (exp == 0) {
    bits = sign;
  } else if (exp == 31) {
    bits = sign | 0x7F800000u | (mant << 13);
  } else {
    bits = sign | ((exp + 112u) << 23) | (mant << 13);
  }
  return std::bit_cast<float>(bits);
}

inline void DecodeRgb565(uint16_t c, uint8_t out[4]) noexcept {
  const uint8_t r = static_cast<uint8_t>((c >> 11) & 0x1Fu);
  const uint8_t g = static_cast<uint8_t>((c >> 5) & 0x3Fu);
  const uint8_t b = static_cast<uint8_t>(c & 0x1Fu);
  out[0] = static_cast<uint8_t>((r << 3) | (r >> 2));
  out[1] = static_cast<uint8_t>((g << 2) | (g >> 4));
  out[2] = static_cast<uint8_t>((b << 3) | (b >> 2));
  out[3] = 255u;
}

inline void DecodeBc4Block(const uint8_t raw[8], uint8_t out16[16]) noexcept {
  uint8_t pal[8]{};
  pal[0] = raw[0];
  pal[1] = raw[1];
  if (pal[0] > pal[1]) {
    for (int i = 1; i <= 6; ++i) {
      pal[i + 1] = static_cast<uint8_t>(((7 - i) * pal[0] + i * pal[1]) / 7);
    }
  } else {
    for (int i = 1; i <= 4; ++i) {
      pal[i + 1] = static_cast<uint8_t>(((5 - i) * pal[0] + i * pal[1]) / 5);
    }
    pal[6] = 0u;
    pal[7] = 255u;
  }
  uint64_t bits = 0;
  for (int k = 0; k < 6; ++k) {
    bits |= static_cast<uint64_t>(raw[2 + k]) << (k * 8);
  }
  for (uint32_t pidx = 0u; pidx < 16u; ++pidx) {
    out16[pidx] = pal[(bits >> (pidx * 3u)) & 0x7u];
  }
}

void DecodeTightBc3Rgba8(const uint8_t* src, uint32_t width, uint32_t height,
                         std::vector<uint8_t>& out_rgba8) {
  out_rgba8.resize(size_t(width) * size_t(height) * 4u);
  const uint32_t bw = std::max(1u, (width + 3u) / 4u);
  const uint32_t bh = std::max(1u, (height + 3u) / 4u);
  for (uint32_t by = 0; by < bh; ++by) {
    for (uint32_t bx = 0; bx < bw; ++bx) {
      const uint8_t* raw = src + (size_t(by) * bw + bx) * 16u;
      uint8_t a_out[16]{};
      DecodeBc4Block(raw, a_out);
      const uint8_t* cblk = raw + 8u;
      const uint16_t c0 = LoadLe16Local(cblk + 0u);
      const uint16_t c1 = LoadLe16Local(cblk + 2u);
      uint8_t pal[4][4]{};
      DecodeRgb565(c0, pal[0]);
      DecodeRgb565(c1, pal[1]);
      for (int ch = 0; ch < 3; ++ch) {
        pal[2][ch] = static_cast<uint8_t>((2 * pal[0][ch] + pal[1][ch]) / 3);
        pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2 * pal[1][ch]) / 3);
      }
      const uint32_t bits = static_cast<uint32_t>(cblk[4]) |
                            (static_cast<uint32_t>(cblk[5]) << 8) |
                            (static_cast<uint32_t>(cblk[6]) << 16) |
                            (static_cast<uint32_t>(cblk[7]) << 24);
      for (uint32_t py = 0; py < 4u; ++py) {
        const uint32_t y = by * 4u + py;
        if (y >= height) continue;
        uint8_t* row = out_rgba8.data() + size_t(y) * width * 4u;
        for (uint32_t px = 0; px < 4u; ++px) {
          const uint32_t x = bx * 4u + px;
          if (x >= width) continue;
          const uint32_t pidx = py * 4u + px;
          const uint32_t ci = (bits >> (pidx * 2u)) & 0x3u;
          row[x * 4u + 0u] = pal[ci][0];
          row[x * 4u + 1u] = pal[ci][1];
          row[x * 4u + 2u] = pal[ci][2];
          row[x * 4u + 3u] = a_out[pidx];
        }
      }
    }
  }
}

bool DecodeGuestTextureRgba8(const uint8_t* guest_src, size_t avail_bytes, uint32_t width,
                              uint32_t height, uint32_t raw_fmt, bool tiled, uint32_t pitch_px,
                              uint32_t endian, uint32_t swizzle_raw,
                              std::vector<uint8_t>& out_rgba8, bool keep_blocks = false) {
  const uint32_t fmt = CanonicalTextureFormat(raw_fmt);
  if (!guest_src || avail_bytes < 4u || fmt == 0xFFFFFFFFu || width == 0 || height == 0 ||
      width > 4096 || height > 4096) {
    return false;
  }
  const uint32_t swz = (swizzle_raw >> 1) & 0xFFFu;
  const bool identity_swz = (swz == ((3u << 9) | (2u << 6) | (1u << 3) | 0u));
  const bool alpha_mask = raw_fmt == 8 || raw_fmt == 59 ||
      (fmt == 2 && (swz >> 9) == 0 && ((swz & 511) == 0444 || (swz & 511) == 0555));
  if (keep_blocks) {
    if ((fmt != 18 && fmt != 20) || !identity_swz || width % 4 || height % 4) return false;
    out_rgba8.resize(size_t(width) * height / (fmt == 18 ? 2 : 1));
  } else {
    out_rgba8.assign(size_t(width) * size_t(height) * 4u, 255u);
  }

  auto write_pixel = [&](uint32_t x, uint32_t y, uint8_t rgba[4]) {
    uint8_t* dst = out_rgba8.data() + (size_t(y) * width + x) * 4u;
    if (alpha_mask) {
      dst[0] = dst[1] = dst[2] = 255;
      dst[3] = rgba[3];
    } else if (identity_swz) {
      std::memcpy(dst, rgba, 4);
    } else {
      ApplySwizzle(rgba, swz, dst);
    }
  };

  if (fmt == 2u) {  // k_8 / A8
    const uint32_t row_pitch_lin = AlignUpU32(std::max(width, pitch_px), 256u);
    const uint32_t tiled_pitch = AlignUpU32(std::max(width, pitch_px), 32u);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const size_t offset = tiled ? GetTiledByteOffset2D(x, y, tiled_pitch, 0u)
                                    : size_t(y) * row_pitch_lin + x;
        constexpr uint32_t lane_xor[] = {0, 1, 3, 2};
        const size_t off = offset ^ lane_xor[endian & 3u];
        if (off >= avail_bytes) return false;
        const uint8_t v = guest_src[off];
        uint8_t rgba[4]{v, v, v, v};
        write_pixel(x, y, rgba);
      }
    }
    return true;
  }
  if (fmt == 3u || fmt == 4u || fmt == 10u || fmt == 15u) {
    const uint32_t row_pitch_lin = AlignUpU32(std::max(width, pitch_px), 128u);
    const uint32_t tiled_pitch = AlignUpU32(std::max(width, pitch_px), 32u);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const size_t byte_off = tiled ? GetTiledByteOffset2D(x, y, tiled_pitch, 1u)
                                      : ((size_t(y) * row_pitch_lin + x) * 2u);
        if (byte_off + 2u > avail_bytes) return false;
        const uint32_t p16 = ApplyEndian16(guest_src + byte_off, endian);
        uint8_t rgba[4]{255u, 255u, 255u, 255u};
        if (fmt == 10u) {
          rgba[0] = static_cast<uint8_t>(p16 & 0xFFu);
          rgba[1] = static_cast<uint8_t>((p16 >> 8) & 0xFFu);
          rgba[2] = 0u;
          rgba[3] = 255u;
        } else if (fmt == 4u) {
          DecodeRgb565(static_cast<uint16_t>(p16), rgba);
        } else if (fmt == 3u) {
          const uint8_t r5 = static_cast<uint8_t>((p16 >> 10) & 0x1Fu);
          const uint8_t g5 = static_cast<uint8_t>((p16 >> 5) & 0x1Fu);
          const uint8_t b5 = static_cast<uint8_t>(p16 & 0x1Fu);
          rgba[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
          rgba[1] = static_cast<uint8_t>((g5 << 3) | (g5 >> 2));
          rgba[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
          rgba[3] = ((p16 & 0x8000u) != 0u) ? 255u : 0u;
        } else {
          rgba[0] = static_cast<uint8_t>(((p16 >> 8) & 0xFu) * 17u);
          rgba[1] = static_cast<uint8_t>(((p16 >> 4) & 0xFu) * 17u);
          rgba[2] = static_cast<uint8_t>((p16 & 0xFu) * 17u);
          rgba[3] = static_cast<uint8_t>(((p16 >> 12) & 0xFu) * 17u);
        }
        write_pixel(x, y, rgba);
      }
    }
    return true;
  }
  if (fmt == 11u || fmt == 12u) {
    const uint32_t row_pitch_lin = AlignUpU32(std::max(width, pitch_px), 128u);
    const uint32_t tiled_pitch = AlignUpU32(std::max(width, pitch_px), 32u);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; x += 2u) {
        const size_t b0 = tiled ? GetTiledByteOffset2D(x, y, tiled_pitch, 1u)
                                : ((size_t(y) * row_pitch_lin + x) * 2u);
        if (b0 + 4u > avail_bytes) return false;
        const uint32_t w = ApplyEndian32(guest_src + b0, endian);
        uint8_t y0, y1, cr, cb;
        if (fmt == 11u) {
          y0 = static_cast<uint8_t>(w & 0xFFu);
          cb = static_cast<uint8_t>((w >> 8) & 0xFFu);
          y1 = static_cast<uint8_t>((w >> 16) & 0xFFu);
          cr = static_cast<uint8_t>((w >> 24) & 0xFFu);
        } else {
          cb = static_cast<uint8_t>(w & 0xFFu);
          y0 = static_cast<uint8_t>((w >> 8) & 0xFFu);
          cr = static_cast<uint8_t>((w >> 16) & 0xFFu);
          y1 = static_cast<uint8_t>((w >> 24) & 0xFFu);
        }
        const uint8_t ys[2]{y0, y1};
        const float crf = static_cast<float>(cr) - 128.0f;
        const float cbf = static_cast<float>(cb) - 128.0f;
        for (uint32_t k = 0; k < 2u && (x + k) < width; ++k) {
          const float yf = 1.1641f * (static_cast<float>(ys[k]) - 16.0f);
          uint8_t rgba[4]{
              static_cast<uint8_t>(std::clamp(static_cast<int>(yf + 1.5958f * crf), 0, 255)),
              static_cast<uint8_t>(
                  std::clamp(static_cast<int>(yf - 0.8135f * crf - 0.3914f * cbf), 0, 255)),
              static_cast<uint8_t>(std::clamp(static_cast<int>(yf + 2.0178f * cbf), 0, 255)),
              255u,
          };
          write_pixel(x + k, y, rgba);
        }
      }
    }
    return true;
  }
  if (fmt == 6u || fmt == 7u) {
    const uint32_t row_pitch_lin = AlignUpU32(std::max(width, pitch_px), 64u);
    const uint32_t tiled_pitch = AlignUpU32(std::max(width, pitch_px), 32u);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const size_t byte_off = tiled ? GetTiledByteOffset2D(x, y, tiled_pitch, 2u)
                                      : ((size_t(y) * row_pitch_lin + x) * 4u);
        if (byte_off + 4u > avail_bytes) return false;
        const uint32_t w = ApplyEndian32(guest_src + byte_off, endian);
        uint8_t rgba[4]{};
        if (fmt == 6u) {
          rgba[0] = static_cast<uint8_t>(w & 0xFFu);
          rgba[1] = static_cast<uint8_t>((w >> 8) & 0xFFu);
          rgba[2] = static_cast<uint8_t>((w >> 16) & 0xFFu);
          rgba[3] = static_cast<uint8_t>((w >> 24) & 0xFFu);
        } else {
          rgba[0] = static_cast<uint8_t>((w & 0x3FFu) >> 2);
          rgba[1] = static_cast<uint8_t>(((w >> 10) & 0x3FFu) >> 2);
          rgba[2] = static_cast<uint8_t>(((w >> 20) & 0x3FFu) >> 2);
          rgba[3] = static_cast<uint8_t>(((w >> 30) & 0x3u) * 85u);
        }
        write_pixel(x, y, rgba);
      }
    }
    return true;
  }
  if (fmt == 26u || fmt == 32u) {
    const uint32_t row_pitch_lin = AlignUpU32(std::max(width, pitch_px), 32u);
    const uint32_t tiled_pitch = AlignUpU32(std::max(width, pitch_px), 32u);
    for (uint32_t y = 0; y < height; ++y) {
      for (uint32_t x = 0; x < width; ++x) {
        const size_t byte_off = tiled ? GetTiledByteOffset2D(x, y, tiled_pitch, 3u)
                                      : ((size_t(y) * row_pitch_lin + x) * 8u);
        if (byte_off + 8u > avail_bytes) return false;
        uint8_t rgba[4]{};
        for (int c = 0; c < 4; ++c) {
          const uint16_t raw16 =
              static_cast<uint16_t>(ApplyEndian16(guest_src + byte_off + size_t(c) * 2u, endian));
          if (fmt == 26u) {
            rgba[c] = static_cast<uint8_t>(raw16 >> 8);
          } else {
            const float fval = HalfToFloatLocal(raw16);
            rgba[c] = static_cast<uint8_t>(
                std::clamp(std::isfinite(fval) ? (fval * 255.0f) : 0.0f, 0.0f, 255.0f));
          }
        }
        write_pixel(x, y, rgba);
      }
    }
    return true;
  }
  if (fmt == 18u || fmt == 19u || fmt == 20u || fmt == 49u) {
    const bool is_dxt1 = (fmt == 18u);
    const bool is_dxt3 = (fmt == 19u);
    const bool is_dxt5 = (fmt == 20u);
    const bool is_dxn = (fmt == 49u);
    const uint32_t bw = std::max(1u, (width + 3u) / 4u);
    const uint32_t bh = std::max(1u, (height + 3u) / 4u);
    const uint32_t raw_pitch_blk = std::max(bw, (pitch_px + 3u) / 4u);
    const uint32_t pitch_blocks_lin = AlignUpU32(raw_pitch_blk, is_dxt1 ? 32u : 16u);
    const uint32_t pitch_blocks_tiled = AlignUpU32(raw_pitch_blk, 32u);
    const uint32_t bpb_log2 = is_dxt1 ? 3u : 4u;
    const uint32_t block_stride = is_dxt1 ? 8u : 16u;
    uint8_t raw[16]{};

    for (uint32_t by = 0; by < bh; ++by) {
      for (uint32_t bx = 0; bx < bw; ++bx) {
        const size_t byte_off =
            tiled ? GetTiledByteOffset2D(bx, by, pitch_blocks_tiled, bpb_log2)
                  : ((size_t(by) * pitch_blocks_lin + bx) * block_stride);
        if (byte_off + block_stride > avail_bytes) return false;
        SwapBlock8in16(guest_src + byte_off, raw, block_stride, endian);
        if (keep_blocks) {
          std::memcpy(out_rgba8.data() + (size_t(by) * bw + bx) * block_stride, raw, block_stride);
          continue;
        }

        if (is_dxn) {
          uint8_t bc_r[16]{}, bc_g[16]{};
          DecodeBc4Block(raw + 0u, bc_r);
          DecodeBc4Block(raw + 8u, bc_g);
          for (uint32_t py = 0; py < 4u; ++py) {
            const uint32_t y = by * 4u + py;
            if (y >= height) continue;
            for (uint32_t px = 0; px < 4u; ++px) {
              const uint32_t x = bx * 4u + px;
              if (x >= width) continue;
              const uint32_t pidx = py * 4u + px;
              uint8_t rgba[4]{bc_r[pidx], bc_g[pidx], 255u, 255u};
              write_pixel(x, y, rgba);
            }
          }
          continue;
        }

        const uint8_t* cblk = is_dxt1 ? raw : (raw + 8u);
        const uint16_t c0 = LoadLe16Local(cblk + 0u);
        const uint16_t c1 = LoadLe16Local(cblk + 2u);
        uint8_t pal[4][4]{};
        DecodeRgb565(c0, pal[0]);
        DecodeRgb565(c1, pal[1]);
        if (c0 > c1 || !is_dxt1) {
          for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((2 * pal[0][ch] + pal[1][ch]) / 3);
            pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2 * pal[1][ch]) / 3);
          }
          pal[2][3] = 255u;
          pal[3][3] = 255u;
        } else {
          for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((pal[0][ch] + pal[1][ch]) / 2);
            pal[3][ch] = 0u;
          }
          pal[2][3] = 255u;
          pal[3][3] = 0u;
        }
        const uint32_t bits = static_cast<uint32_t>(cblk[4]) |
                              (static_cast<uint32_t>(cblk[5]) << 8) |
                              (static_cast<uint32_t>(cblk[6]) << 16) |
                              (static_cast<uint32_t>(cblk[7]) << 24);
        uint8_t a_out[16]{};
        if (is_dxt5) DecodeBc4Block(raw, a_out);
        for (uint32_t py = 0; py < 4u; ++py) {
          const uint32_t y = by * 4u + py;
          if (y >= height) continue;
          for (uint32_t px = 0; px < 4u; ++px) {
            const uint32_t x = bx * 4u + px;
            if (x >= width) continue;
            const uint32_t pidx = py * 4u + px;
            const uint32_t ci = (bits >> (pidx * 2u)) & 0x3u;
            uint8_t alpha = pal[ci][3];
            if (is_dxt5) {
              alpha = a_out[pidx];
            } else if (is_dxt3) {
              const uint8_t ab = raw[pidx >> 1];
              const uint8_t a4 = ((pidx & 1u) != 0u) ? ((ab >> 4) & 0xFu) : (ab & 0xFu);
              alpha = static_cast<uint8_t>(a4 * 17u);
            }
            uint8_t rgba[4]{pal[ci][0], pal[ci][1], pal[ci][2], alpha};
            write_pixel(x, y, rgba);
          }
        }
      }
    }
    return true;
  }
  if (fmt == 58u || fmt == 59u || fmt == 60u) {
    const bool is_dxt5a = (fmt == 59u);
    const bool is_ctx1 = (fmt == 60u);
    const uint32_t bw = std::max(1u, (width + 3u) / 4u);
    const uint32_t bh = std::max(1u, (height + 3u) / 4u);
    const uint32_t raw_pitch_blk = std::max(bw, (pitch_px + 3u) / 4u);
    const uint32_t pitch_blocks_lin = AlignUpU32(raw_pitch_blk, 32u);
    const uint32_t pitch_blocks_tiled = AlignUpU32(raw_pitch_blk, 32u);
    uint8_t raw[8]{};
    for (uint32_t by = 0; by < bh; ++by) {
      for (uint32_t bx = 0; bx < bw; ++bx) {
        const size_t byte_off = tiled ? GetTiledByteOffset2D(bx, by, pitch_blocks_tiled, 3u)
                                      : ((size_t(by) * pitch_blocks_lin + bx) * 8u);
        if (byte_off + 8u > avail_bytes) return false;
        SwapBlock8in16(guest_src + byte_off, raw, 8u, endian);
        uint8_t a_out[16]{};
        if (is_dxt5a) DecodeBc4Block(raw, a_out);
        uint8_t ctx_pal[4][2]{};
        uint32_t ctx_bits = 0u;
        if (is_ctx1) {
          ctx_pal[0][0] = raw[0]; ctx_pal[0][1] = raw[1];
          ctx_pal[1][0] = raw[2]; ctx_pal[1][1] = raw[3];
          ctx_pal[2][0] = static_cast<uint8_t>((2 * ctx_pal[0][0] + ctx_pal[1][0]) / 3);
          ctx_pal[2][1] = static_cast<uint8_t>((2 * ctx_pal[0][1] + ctx_pal[1][1]) / 3);
          ctx_pal[3][0] = static_cast<uint8_t>((ctx_pal[0][0] + 2 * ctx_pal[1][0]) / 3);
          ctx_pal[3][1] = static_cast<uint8_t>((ctx_pal[0][1] + 2 * ctx_pal[1][1]) / 3);
          ctx_bits = static_cast<uint32_t>(raw[4]) | (static_cast<uint32_t>(raw[5]) << 8) |
                     (static_cast<uint32_t>(raw[6]) << 16) | (static_cast<uint32_t>(raw[7]) << 24);
        }
        for (uint32_t py = 0; py < 4u; ++py) {
          const uint32_t y = by * 4u + py;
          if (y >= height) continue;
          for (uint32_t px = 0; px < 4u; ++px) {
            const uint32_t x = bx * 4u + px;
            if (x >= width) continue;
            const uint32_t pidx = py * 4u + px;
            if (is_ctx1) {
              const uint32_t ci = (ctx_bits >> (pidx * 2u)) & 0x3u;
              uint8_t rgba[4]{ctx_pal[ci][0], ctx_pal[ci][1], 255u, 255u};
              write_pixel(x, y, rgba);
            } else {
              uint8_t a = is_dxt5a ? a_out[pidx]
                                   : static_cast<uint8_t>(
                                         ((raw[pidx >> 1] >> ((pidx & 1u) * 4u)) & 0xFu) * 17u);
              uint8_t rgba[4]{a, a, a, a};
              write_pixel(x, y, rgba);
            }
          }
        }
      }
    }
    return true;
  }
  return false;
}

size_t EstimateLinearTextureBytes(uint32_t width, uint32_t height, uint32_t raw_fmt,
                                  uint32_t pitch_px, size_t avail_bytes) noexcept {
  const uint32_t fmt = CanonicalTextureFormat(raw_fmt);
  if (fmt == 0xFFFFFFFFu || width == 0u || height == 0u) return 0u;
  if (fmt == 2u) {
    const uint32_t rp = AlignUpU32(std::max(width, pitch_px), 256u);
    return std::min(avail_bytes, size_t(height) * rp);
  }
  if (fmt == 3u || fmt == 4u || fmt == 10u || fmt == 15u || fmt == 11u || fmt == 12u) {
    const uint32_t rp = AlignUpU32(std::max(width, pitch_px), 128u);
    return std::min(avail_bytes, size_t(height) * rp * 2u);
  }
  if (fmt == 6u || fmt == 7u) {
    const uint32_t rp = AlignUpU32(std::max(width, pitch_px), 64u);
    return std::min(avail_bytes, size_t(height) * rp * 4u);
  }
  if (fmt == 18u || fmt == 19u || fmt == 20u || fmt == 49u) {
    const bool dxt1 = (fmt == 18u);
    const uint32_t bw = std::max(1u, (width + 3u) / 4u);
    const uint32_t bh = std::max(1u, (height + 3u) / 4u);
    const uint32_t pb = AlignUpU32(std::max(bw, (pitch_px + 3u) / 4u), dxt1 ? 32u : 16u);
    return std::min(avail_bytes, size_t(bh) * pb * (dxt1 ? 8u : 16u));
  }
  if (fmt == 58u || fmt == 59u || fmt == 60u) {
    const uint32_t bw = std::max(1u, (width + 3u) / 4u);
    const uint32_t bh = std::max(1u, (height + 3u) / 4u);
    const uint32_t pb = AlignUpU32(std::max(bw, (pitch_px + 3u) / 4u), 32u);
    return std::min(avail_bytes, size_t(bh) * pb * 8u);
  }
  return 0u;
}

uint64_t ComputeFastSampleHash(const uint8_t* ptr, size_t byte_len) noexcept {
  if (!ptr || byte_len == 0u) return 0u;
  uint64_t h = 0xCBF29CE484222325ULL ^ uint64_t(byte_len);
  const size_t head = std::min<size_t>(byte_len, 256u);
  for (size_t i = 0u; i + 8u <= head; i += 8u) {
    uint64_t w = 0;
    std::memcpy(&w, ptr + i, sizeof(w));
    h ^= w;
    h *= 0x100000001B3ULL;
  }
  if (byte_len > 256u) {
    const size_t step = std::max<size_t>(64u, byte_len / 64u);
    for (size_t i = 256u; i + 8u <= byte_len; i += step) {
      uint64_t w = 0;
      std::memcpy(&w, ptr + i, sizeof(w));
      h ^= w ^ uint64_t(i);
      h *= 0x100000001B3ULL;
    }
    uint64_t tail = 0;
    std::memcpy(&tail, ptr + byte_len - 8u, sizeof(tail));
    h ^= tail;
    h *= 0x100000001B3ULL;
  }
  return h ^ (h >> 32);
}

#if !REX_PLATFORM_IOS
bool ReadFileBytes(const std::filesystem::path& path, std::vector<uint8_t>& out_bytes) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in.is_open()) return false;
  const std::streamoff sz = in.tellg();
  if (sz <= 0) return false;
  out_bytes.resize(static_cast<size_t>(sz));
  in.seekg(0, std::ios::beg);
  return static_cast<bool>(in.read(reinterpret_cast<char*>(out_bytes.data()), sz));
}

SDL_GPUTextureFormat ProbeSupportedDepthFormat(SDL_GPUDevice* device) {
  constexpr SDL_GPUTextureFormat kCandidates[] = {
      SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT,
      SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
      SDL_GPU_TEXTUREFORMAT_D24_UNORM,
      SDL_GPU_TEXTUREFORMAT_D16_UNORM,
  };
  for (SDL_GPUTextureFormat fmt : kCandidates) {
    if (SDL_GPUTextureSupportsFormat(device, fmt, SDL_GPU_TEXTURETYPE_2D,
                                    SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
      return fmt;
    }
  }
  return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
}

void CopyCString(char* dst, size_t dst_size, const char* src) noexcept {
  if (!dst || dst_size == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  size_t i = 0;
  for (; i + 1 < dst_size && src[i] != '\0'; ++i) dst[i] = src[i];
  dst[i] = '\0';
}
#endif

void ComputeStatsOnRgba8(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height,
                         float& out_luma, float& out_chroma, bool& out_mono) {
  out_luma = 0.0f;
  out_chroma = 0.0f;
  out_mono = false;
  if (width == 0 || height == 0 || rgba.size() < size_t(width) * height * 4u) return;
  const uint32_t sx = std::max<uint32_t>(1u, width / 16u);
  const uint32_t sy = std::max<uint32_t>(1u, height / 16u);
  const uint8_t* px = rgba.data();
  auto accum = [&](bool req_alpha, uint32_t& cnt, double& sl, double& sc) {
    cnt = 0;
    sl = 0.0;
    sc = 0.0;
    for (uint32_t y = 0; y < height; y += sy) {
      const size_t row = size_t(y) * width;
      for (uint32_t x = 0; x < width; x += sx) {
        const uint8_t* p = px + (row + x) * 4u;
        if (req_alpha && p[3] < 16u) continue;
        const float r = float(p[0]) * (1.0f / 255.0f);
        const float g = float(p[1]) * (1.0f / 255.0f);
        const float b = float(p[2]) * (1.0f / 255.0f);
        sl += 0.299 * r + 0.587 * g + 0.114 * b;
        sc += double(std::max({r, g, b}) - std::min({r, g, b}));
        ++cnt;
      }
    }
  };
  uint32_t cnt = 0;
  double sl = 0.0, sc = 0.0;
  accum(true, cnt, sl, sc);
  if (cnt == 0) accum(false, cnt, sl, sc);
  if (cnt > 0) {
    out_luma = float(sl / cnt);
    out_chroma = float(sc / cnt);
    out_mono = (out_chroma < 0.045f);
  }
}

uint32_t MipCountForSize(uint32_t w, uint32_t h, bool gen_mips) noexcept {
  if (!gen_mips) return 1u;
  uint32_t m = 1u;
  uint32_t d = std::max(w, h);
  while (d > 1u && m < 8u) {
    d >>= 1u;
    ++m;
  }
  return m;
}

}  // namespace

void ComputeTargetAndOutputResolution(uint32_t& out_render_w, uint32_t& out_render_h,
                                      uint32_t& out_final_w, uint32_t& out_final_h,
                                      bool& out_use_fsr, float& out_fsr_sharp,
                                      bool& out_point_filter) noexcept {
  const int res_opt = g_res_scale_opt.load(std::memory_order_acquire);
  const int tex_opt = g_tex_upscale_opt.load(std::memory_order_acquire);
  out_fsr_sharp = g_fsr_sharp_stops.load(std::memory_order_acquire);
  out_point_filter = (tex_opt == 3);
  out_use_fsr = (tex_opt == 2);

  uint32_t win_w = g_window_phys_w.load(std::memory_order_relaxed);
  uint32_t win_h = g_window_phys_h.load(std::memory_order_relaxed);
  win_w = std::clamp(win_w, 320u, 3840u);
  win_h = std::clamp(win_h, 180u, 2160u);
  // Fit a 16:9 frame cleanly inside physical window bounds.
  uint32_t fit_w = win_w;
  uint32_t fit_h = (win_w * 9u + 8u) / 16u;
  if (fit_h > win_h) {
    fit_h = win_h;
    fit_w = (win_h * 16u + 4u) / 9u;
  }
  fit_w = std::max(320u, fit_w & ~1u);
  fit_h = std::max(180u, fit_h & ~1u);

  switch (res_opt) {
    case 0: out_render_w = 320;  out_render_h = 180;  break;
    case 1: out_render_w = 640;  out_render_h = 360;  break;
    case 2: out_render_w = 960;  out_render_h = 540;  break;
    case 4: out_render_w = 1920; out_render_h = 1080; break;
    case 5: out_render_w = 2560; out_render_h = 1440; break;
    case 6: out_render_w = 3840; out_render_h = 2160; break;
    case 7:
      out_render_w = fit_w;
      out_render_h = fit_h;
      break;
    case 3:
    default:
      out_render_w = 1280;
      out_render_h = 720;
      break;
  }

  if (out_use_fsr && res_opt != 7 && fit_w > out_render_w) {
    // Cap FSR EASU auto-upscale target at 1440p unless Window-Matched / 4K explicitly chose larger.
    out_final_w = std::min(fit_w, 2560u) & ~1u;
    out_final_h = std::min(fit_h, 1440u) & ~1u;
    if (out_final_w < out_render_w || out_final_h < out_render_h) {
      out_final_w = out_render_w;
      out_final_h = out_render_h;
    }
  } else {
    out_final_w = out_render_w;
    out_final_h = out_render_h;
  }
#if !REX_PLATFORM_IOS
  out_use_fsr = out_use_fsr && (out_final_w > out_render_w || out_final_h > out_render_h);
#endif
}

NativeRenderer& GetGlobalRenderer() noexcept {
  static NativeRenderer g_instance;
  return g_instance;
}

#if !REX_PLATFORM_IOS
bool NativeRenderer::Initialize(bool debug_mode) {
  if (init_failed_) return false;
  if (device_ != nullptr) return true;

  if (!SDL_WasInit(SDL_INIT_VIDEO)) {
    SDL_SetHint("SDL_WINDOWS_ENABLE_MESSAGELOOP", "0");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
      last_error_ = std::string("SDL_InitSubSystem(VIDEO): ") + SDL_GetError();
      init_failed_ = true;
      REXLOG_ERROR("[NativeRenderer] {}", last_error_);
      return false;
    }
  }

  struct DriverCandidate {
    SDL_GPUShaderFormat formats;
    const char* name;
  };
  const char* platform = SDL_GetPlatform();
  const bool is_apple = platform &&
      (std::strcmp(platform, "macOS") == 0 || std::strcmp(platform, "iOS") == 0);
  const DriverCandidate apple_order[] = {
      {SDL_GPU_SHADERFORMAT_MSL, "metal"},
      {SDL_GPU_SHADERFORMAT_SPIRV, "vulkan"},
      {SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, nullptr},
  };
  const DriverCandidate default_order[] = {
      {SDL_GPU_SHADERFORMAT_SPIRV, "vulkan"},
      {SDL_GPU_SHADERFORMAT_DXIL, "direct3d12"},
      {SDL_GPU_SHADERFORMAT_MSL, "metal"},
      {SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL, nullptr},
  };
  const DriverCandidate* order = is_apple ? apple_order : default_order;
  const size_t order_count = is_apple ? std::size(apple_order) : std::size(default_order);

  std::string first_err;
  for (size_t i = 0; i < order_count && device_ == nullptr; ++i) {
    device_ = SDL_CreateGPUDevice(order[i].formats, debug_mode, order[i].name);
    if (device_ == nullptr && first_err.empty()) first_err = SDL_GetError();
  }
  if (!device_) {
    last_error_ = "SDL_CreateGPUDevice failed: " +
                  (!first_err.empty() ? first_err : std::string(SDL_GetError()));
    init_failed_ = true;
    REXLOG_ERROR("[NativeRenderer] {}", last_error_);
    return false;
  }

  const SDL_GPUShaderFormat supported = SDL_GetGPUShaderFormats(device_);
  if (supported & SDL_GPU_SHADERFORMAT_SPIRV) {
    sdl_shader_fmt_ = SDL_GPU_SHADERFORMAT_SPIRV;
    shader_format_name_ = "SPIR-V";
  } else if (supported & SDL_GPU_SHADERFORMAT_DXIL) {
    sdl_shader_fmt_ = SDL_GPU_SHADERFORMAT_DXIL;
    shader_format_name_ = "DXIL";
  } else if (supported & SDL_GPU_SHADERFORMAT_MSL) {
    sdl_shader_fmt_ = SDL_GPU_SHADERFORMAT_MSL;
    shader_format_name_ = "MSL";
  } else {
    last_error_ = "No supported SDL_GPU shader format";
    init_failed_ = true;
    ReleaseGpuResources();
    return false;
  }

  driver_name_ = SDL_GetGPUDeviceDriver(device_);
  depth_format_ = ProbeSupportedDepthFormat(device_);

  bool want_fsr = false, want_point = false;
  float fsr_sharp = 0.20f;
  ComputeTargetAndOutputResolution(target_width_, target_height_, output_width_, output_height_,
                                   want_fsr, fsr_sharp, want_point);
  current_viewport_ = Viewport{0.0f, 0.0f, float(target_width_), float(target_height_),
                                      0.0f, 1.0f};
  current_scissor_ = Scissor{0, 0, int(target_width_), int(target_height_)};

  if (!CreateOffscreenTargetsAndFallback() || !CreatePassPipelines()) {
    if (last_error_.empty()) {
      last_error_ = std::string("NativeRenderer init failed: ") + SDL_GetError();
    }
    init_failed_ = true;
    REXLOG_ERROR("[NativeRenderer] {}", last_error_);
    ReleaseGpuResources();
    return false;
  }

  last_hd_generation_ = peggle2::hd::GetHdTexturePack().GetGeneration();
  REXLOG_INFO("[NativeRenderer] Initialized SDL_GPU driver={} shader={} res={}x{} out={}x{}",
              driver_name_ ? driver_name_ : "?", shader_format_name_, target_width_, target_height_,
              output_width_, output_height_);
  return true;
}

bool NativeRenderer::CreateOffscreenTargetsAndFallback() {
  if (!ResizeRenderTargets(target_width_, target_height_, output_width_, output_height_,
                           true, true)) {
    return false;
  }

  SDL_GPUBufferCreateInfo vbi{};
  vbi.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
  vbi.size = kVertexBufferCapacity;
  vertex_buffer_ = SDL_CreateGPUBuffer(device_, &vbi);

  SDL_GPUBufferCreateInfo ibi{};
  ibi.usage = SDL_GPU_BUFFERUSAGE_INDEX;
  ibi.size = kIndexBufferCapacity;
  index_buffer_ = SDL_CreateGPUBuffer(device_, &ibi);

  SDL_GPUTransferBufferCreateInfo ftbi{};
  ftbi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  ftbi.size = kVertexBufferCapacity + kIndexBufferCapacity;
  frame_upload_tb_ = SDL_CreateGPUTransferBuffer(device_, &ftbi);
  if (!vertex_buffer_ || !index_buffer_ || !frame_upload_tb_) return false;

  auto make_sampler = [&](SDL_GPUFilter f, SDL_GPUSamplerAddressMode addr) -> SDL_GPUSampler* {
    SDL_GPUSamplerCreateInfo sci{};
    sci.min_filter = f;
    sci.mag_filter = f;
    sci.mipmap_mode = (f == SDL_GPU_FILTER_LINEAR) ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR
                                                   : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sci.address_mode_u = addr;
    sci.address_mode_v = addr;
    sci.address_mode_w = addr;
    return SDL_CreateGPUSampler(device_, &sci);
  };
  linear_sampler_ = make_sampler(SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
  linear_wrap_sampler_ = make_sampler(SDL_GPU_FILTER_LINEAR, SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
  point_sampler_ = make_sampler(SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE);
  point_wrap_sampler_ = make_sampler(SDL_GPU_FILTER_NEAREST, SDL_GPU_SAMPLERADDRESSMODE_REPEAT);
  if (!linear_sampler_ || !linear_wrap_sampler_ || !point_sampler_ || !point_wrap_sampler_) {
    return false;
  }

  // Create 1x1 white and 4x4 magenta/black diagnostic textures.
  auto make_tiny_tex = [&](uint32_t w, uint32_t h, const uint8_t* rgba) -> Texture* {
    SDL_GPUTextureCreateInfo tci{};
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = w;
    tci.height = h;
    tci.layer_count_or_depth = 1;
    tci.num_levels = 1;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    Texture* tex = SDL_CreateGPUTexture(device_, &tci);
    if (!tex) return nullptr;
    const uint32_t bytes = w * h * 4u;
    SDL_GPUTransferBufferCreateInfo tbi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device_, &tbi);
    if (!tb) {
      SDL_ReleaseGPUTexture(device_, tex);
      return nullptr;
    }
    if (void* mapped = SDL_MapGPUTransferBuffer(device_, tb, false)) {
      std::memcpy(mapped, rgba, bytes);
      SDL_UnmapGPUTransferBuffer(device_, tb);
    }
    if (SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_)) {
      if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd)) {
        SDL_GPUTextureTransferInfo src{tb, 0, w, h};
        SDL_GPUTextureRegion dst{tex, 0, 0, 0, 0, 0, w, h, 1};
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
      }
      SDL_SubmitGPUCommandBuffer(cmd);
    }
    SDL_ReleaseGPUTransferBuffer(device_, tb);
    return tex;
  };

  constexpr uint8_t kWhite[4]{255, 255, 255, 255};
  white_texture_ = make_tiny_tex(1, 1, kWhite);
  uint8_t checker[4 * 4 * 4]{};
  for (uint32_t y = 0; y < 4; ++y) {
    for (uint32_t x = 0; x < 4; ++x) {
      const bool hi = ((x ^ y) & 1u) == 0u;
      const size_t i = (size_t(y) * 4u + x) * 4u;
      checker[i + 0] = hi ? 220u : 28u;
      checker[i + 1] = hi ? 220u : 28u;
      checker[i + 2] = hi ? 220u : 28u;
      checker[i + 3] = 255u;
    }
  }
  fallback_checker_tex_ = make_tiny_tex(4, 4, checker);
  return white_texture_ != nullptr && fallback_checker_tex_ != nullptr;
}

bool NativeRenderer::ResizeRenderTargets(uint32_t new_render_w, uint32_t new_render_h,
                                         uint32_t new_out_w, uint32_t new_out_h,
                                         bool need_fsr_easu, bool need_fsr_rcas) {
  const bool need_offscreen_resize =
      !offscreen_color_ || !offscreen_depth_ ||
      target_width_ != new_render_w || target_height_ != new_render_h;
  const bool need_output_resize =
      output_width_ != new_out_w || output_height_ != new_out_h ||
      (need_fsr_rcas && !fsr_output_color_) || (need_fsr_easu && !fsr_easu_color_) ||
      async_slots_[0].download_tb == nullptr ||
      async_slots_[0].download_tb_bytes < (new_out_w * new_out_h * 4u);

  if (!need_offscreen_resize && !need_output_resize) {
    return true;
  }

  // BeginFrame calls this every tick. Only wait before replacing targets.
  for (uint32_t i = 0; i < kAsyncReadbackSlots; ++i) {
    DrainCompletedSlot(async_slots_[(next_slot_ + i) % kAsyncReadbackSlots], true);
  }
  target_width_ = new_render_w;
  target_height_ = new_render_h;
  output_width_ = new_out_w;
  output_height_ = new_out_h;

  if (need_offscreen_resize) {
    if (offscreen_color_) { SDL_ReleaseGPUTexture(device_, offscreen_color_); offscreen_color_ = nullptr; }
    if (offscreen_depth_) { SDL_ReleaseGPUTexture(device_, offscreen_depth_); offscreen_depth_ = nullptr; }
    ReleaseResolvedSurfaces();

    SDL_GPUTextureCreateInfo ci{};
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = target_width_;
    ci.height = target_height_;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    offscreen_color_ = SDL_CreateGPUTexture(device_, &ci);

    SDL_GPUTextureCreateInfo di{};
    di.type = SDL_GPU_TEXTURETYPE_2D;
    di.format = depth_format_;
    di.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    di.width = target_width_;
    di.height = target_height_;
    di.layer_count_or_depth = 1;
    di.num_levels = 1;
    di.sample_count = SDL_GPU_SAMPLECOUNT_1;
    offscreen_depth_ = SDL_CreateGPUTexture(device_, &di);
    if (!offscreen_color_ || !offscreen_depth_) return false;
  }

  if (fsr_easu_color_) { SDL_ReleaseGPUTexture(device_, fsr_easu_color_); fsr_easu_color_ = nullptr; }
  if (fsr_output_color_) { SDL_ReleaseGPUTexture(device_, fsr_output_color_); fsr_output_color_ = nullptr; }
  if (need_fsr_easu || need_fsr_rcas) {
    SDL_GPUTextureCreateInfo fi{};
    fi.type = SDL_GPU_TEXTURETYPE_2D;
    fi.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    fi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    fi.width = output_width_;
    fi.height = output_height_;
    fi.layer_count_or_depth = 1;
    fi.num_levels = 1;
    fi.sample_count = SDL_GPU_SAMPLECOUNT_1;
    if (need_fsr_easu) {
      fsr_easu_color_ = SDL_CreateGPUTexture(device_, &fi);
      if (!fsr_easu_color_) return false;
    }
    fsr_output_color_ = SDL_CreateGPUTexture(device_, &fi);
    if (!fsr_output_color_) return false;
  }

  const uint32_t needed_tb = output_width_ * output_height_ * 4u;
  for (auto& slot : async_slots_) {
    if (!slot.download_tb || slot.download_tb_bytes < needed_tb ||
        slot.download_tb_bytes > needed_tb * 2u) {
      if (slot.download_tb) SDL_ReleaseGPUTransferBuffer(device_, slot.download_tb);
      SDL_GPUTransferBufferCreateInfo dbi{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, needed_tb, 0};
      slot.download_tb = SDL_CreateGPUTransferBuffer(device_, &dbi);
      slot.download_tb_bytes = slot.download_tb ? needed_tb : 0u;
      slot.has_download = false;
      if (!slot.download_tb) return false;
    }
  }
  return true;
}

bool NativeRenderer::EnsureTextureUploadBuffer(uint32_t needed_bytes) {
  if (tex_upload_tb_ && tex_upload_tb_bytes_ >= needed_bytes) return true;
  if (tex_upload_tb_) SDL_ReleaseGPUTransferBuffer(device_, tex_upload_tb_);
  const uint32_t cap = std::max(needed_bytes, kTextureUploadCapacity);
  SDL_GPUTransferBufferCreateInfo tbi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, cap, 0};
  tex_upload_tb_ = SDL_CreateGPUTransferBuffer(device_, &tbi);
  tex_upload_tb_bytes_ = tex_upload_tb_ ? cap : 0u;
  return tex_upload_tb_ != nullptr;
}

SDL_GPUShader* NativeRenderer::LoadCompiledShader(std::string_view stem, SDL_GPUShaderStage stage,
                                                    uint32_t num_samplers,
                                                    uint32_t num_uniform_buffers,
                                                    const char* dxil_entry) {
  const char* sub_dir = nullptr;
  const char* ext = nullptr;
  const char* entrypoint = "main";
  switch (sdl_shader_fmt_) {
    case SDL_GPU_SHADERFORMAT_SPIRV:
      sub_dir = "spirv";
      ext = ".spv";
      entrypoint = "main";
      break;
    case SDL_GPU_SHADERFORMAT_DXIL:
      sub_dir = "dxil";
      ext = ".dxil";
      entrypoint = dxil_entry ? dxil_entry : (stage == SDL_GPU_SHADERSTAGE_VERTEX ? "VSMain" : "PSMain");
      break;
    case SDL_GPU_SHADERFORMAT_MSL:
      sub_dir = "msl";
      ext = ".msl";
      entrypoint = dxil_entry ? dxil_entry : (stage == SDL_GPU_SHADERSTAGE_VERTEX ? "VSMain" : "PSMain");
      break;
    default:
      return nullptr;
  }

  const char* suffix = (stage == SDL_GPU_SHADERSTAGE_VERTEX) ? "_vs" : "_ps";
  const std::string filename = std::string(stem) + suffix + ext;
  std::filesystem::path shader_path =
      rex::filesystem::GetExecutableFolder() / "shaders" / "compiled" / sub_dir / filename;
  std::vector<uint8_t> code;
  if (!ReadFileBytes(shader_path, code)) {
    REXLOG_ERROR("[NativeRenderer] Missing compiled shader: {}", shader_path.generic_string());
    return nullptr;
  }

  SDL_GPUShaderCreateInfo ci{};
  ci.code_size = code.size();
  ci.code = code.data();
  ci.entrypoint = entrypoint;
  ci.format = sdl_shader_fmt_;
  ci.stage = stage;
  ci.num_samplers = num_samplers;
  ci.num_uniform_buffers = num_uniform_buffers;
  SDL_GPUShader* shader = SDL_CreateGPUShader(device_, &ci);
  if (!shader) {
    REXLOG_ERROR("[NativeRenderer] SDL_CreateGPUShader failed for {} ({}): {}", filename,
                 entrypoint, SDL_GetError());
  }
  return shader;
}

SDL_GPUGraphicsPipeline* NativeRenderer::BuildUIPipelineVariant(SDL_GPUShader* vs,
                                                                SDL_GPUShader* fs,
                                                                const BlendSpec& bs) {
  static constexpr SDL_GPUVertexAttribute kPass1Attrs[] = {
      {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(UIVertex, pos)},
      {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(UIVertex, uv)},
      {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(UIVertex, col)},
  };
  SDL_GPUVertexBufferDescription vb_desc{};
  vb_desc.slot = 0;
  vb_desc.pitch = sizeof(UIVertex);
  vb_desc.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

  SDL_GPUColorTargetDescription color_desc{};
  color_desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  color_desc.blend_state.enable_blend = bs.blend;
  if (bs.blend) {
    color_desc.blend_state.src_color_blendfactor = bs.sc;
    color_desc.blend_state.dst_color_blendfactor = bs.dc;
    color_desc.blend_state.color_blend_op = bs.color_op;
    color_desc.blend_state.src_alpha_blendfactor = bs.sa;
    color_desc.blend_state.dst_alpha_blendfactor = bs.da;
    color_desc.blend_state.alpha_blend_op = bs.alpha_op;
  }
  if (bs.use_mask) {
    color_desc.blend_state.enable_color_write_mask = true;
    color_desc.blend_state.color_write_mask = bs.mask;
  }

  SDL_GPUGraphicsPipelineCreateInfo p_ci{};
  p_ci.vertex_shader = vs;
  p_ci.fragment_shader = fs;
  p_ci.vertex_input_state.vertex_buffer_descriptions = &vb_desc;
  p_ci.vertex_input_state.num_vertex_buffers = 1;
  p_ci.vertex_input_state.vertex_attributes = kPass1Attrs;
  p_ci.vertex_input_state.num_vertex_attributes = 3;
  p_ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  p_ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  p_ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  p_ci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  p_ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  p_ci.target_info.color_target_descriptions = &color_desc;
  p_ci.target_info.num_color_targets = 1;
  p_ci.target_info.depth_stencil_format = depth_format_;
  p_ci.target_info.has_depth_stencil_target = true;
  return SDL_CreateGPUGraphicsPipeline(device_, &p_ci);
}

SDL_GPUGraphicsPipeline* NativeRenderer::BuildFullscreenPipeline(SDL_GPUShader* vs,
                                                                 SDL_GPUShader* fs) {
  if (!vs || !fs) return nullptr;
  SDL_GPUColorTargetDescription color_desc{};
  color_desc.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  SDL_GPUGraphicsPipelineCreateInfo p_ci{};
  p_ci.vertex_shader = vs;
  p_ci.fragment_shader = fs;
  p_ci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  p_ci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  p_ci.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  p_ci.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  p_ci.target_info.color_target_descriptions = &color_desc;
  p_ci.target_info.num_color_targets = 1;
  p_ci.target_info.has_depth_stencil_target = false;
  return SDL_CreateGPUGraphicsPipeline(device_, &p_ci);
}

SDL_GPUGraphicsPipeline* NativeRenderer::GuestUIPipeline(uint32_t control, uint32_t mask) {
  const uint64_t key = (uint64_t(mask) << 32) | control;
  if (auto it = guest_ui_pipelines_.find(key); it != guest_ui_pipelines_.end()) return it->second;
  if (!ui_vs_ || !ui_fs_ || guest_ui_pipelines_.size() >= 64) return nullptr;
  if (control == 0u) {
    BlendSpec spec{false, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO,
                   SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, true,
                   static_cast<SDL_GPUColorComponentFlags>(mask)};
    auto* pipe = BuildUIPipelineVariant(ui_vs_, ui_fs_, spec);
    guest_ui_pipelines_.emplace(key, pipe);
    return pipe;
  }
  constexpr SDL_GPUBlendFactor kFactors[] = {
      SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE,
      SDL_GPU_BLENDFACTOR_INVALID, SDL_GPU_BLENDFACTOR_INVALID,
      SDL_GPU_BLENDFACTOR_SRC_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
      SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
      SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR,
      SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA};
  constexpr SDL_GPUBlendOp kOps[] = {
      SDL_GPU_BLENDOP_ADD, SDL_GPU_BLENDOP_SUBTRACT, SDL_GPU_BLENDOP_MIN,
      SDL_GPU_BLENDOP_MAX, SDL_GPU_BLENDOP_REVERSE_SUBTRACT};
  const auto alpha = (control & (1u << 29)) ? (control >> 16) : control;
  auto valid = [](uint32_t v) { return v < 2 || (v >= 4 && v <= 11); };
  const auto sc = control & 31, dc = (control >> 8) & 31;
  const auto sa = alpha & 31, da = (alpha >> 8) & 31;
  const auto cop = (control >> 5) & 7, aop = (alpha >> 5) & 7;
  if (!valid(sc) || !valid(dc) || !valid(sa) || !valid(da) || cop > 4 || aop > 4) return nullptr;
  auto alpha_factor = [](uint32_t f) { return (f == 4 || f == 5 || f == 8 || f == 9) ? f + 2 : f; };
  BlendSpec spec{true, kFactors[sc], kFactors[dc], kFactors[alpha_factor(sa)],
                 kFactors[alpha_factor(da)], true, static_cast<SDL_GPUColorComponentFlags>(mask),
                 kOps[cop], kOps[aop]};
  auto* pipe = BuildUIPipelineVariant(ui_vs_, ui_fs_, spec);
  guest_ui_pipelines_.emplace(key, pipe);
  return pipe;
}

bool NativeRenderer::CreatePassPipelines() {
  constexpr BlendSpec kBlendSpecs[11] = {
      {false, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE,
       SDL_GPU_BLENDFACTOR_ZERO, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
       SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
       SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_SRC_ALPHA, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO,
       SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO,
       SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ZERO,
       SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
       SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
       SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_DST_ALPHA, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
       SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {true, SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA, SDL_GPU_BLENDFACTOR_DST_ALPHA,
       SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE, false, 0u},
      {false, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDFACTOR_ONE,
       SDL_GPU_BLENDFACTOR_ZERO, true, SDL_GPU_COLORCOMPONENT_A},
  };
  ui_vs_ = LoadCompiledShader("pass1_ui", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, "VSMain");
  ui_fs_ = LoadCompiledShader("pass1_ui", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1, "PSMain");
  if (!ui_vs_ || !ui_fs_) return false;
  for (size_t b = 0; b < pipe_pass1_ui_.size(); ++b) {
    pipe_pass1_ui_[b] = BuildUIPipelineVariant(ui_vs_, ui_fs_, kBlendSpecs[b]);
    if (!pipe_pass1_ui_[b]) return false;
  }

  fsr_vs_ = LoadCompiledShader("fsr1", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, "VSMain");
  fsr_easu_ps_ = LoadCompiledShader("fsr1_easu", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1, "PSEasu");
  fsr_rcas_ps_ = LoadCompiledShader("fsr1_rcas", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1, "PSRcas");
  if (fsr_vs_ && fsr_easu_ps_ && fsr_rcas_ps_) {
    pipe_fsr_easu_ = BuildFullscreenPipeline(fsr_vs_, fsr_easu_ps_);
    pipe_fsr_rcas_ = BuildFullscreenPipeline(fsr_vs_, fsr_rcas_ps_);
  }
  return true;
}
#endif

bool NativeRenderer::BeginFrame(float clear_r, float clear_g, float clear_b, float clear_a) {
  if (!is_ready()) return false;

  uint32_t want_rw = 1280, want_rh = 720, want_ow = 1280, want_oh = 720;
  bool want_fsr = false, want_point = false;
  float fsr_sharp = 0.20f;
  ComputeTargetAndOutputResolution(want_rw, want_rh, want_ow, want_oh, want_fsr, fsr_sharp, want_point);
#if REX_PLATFORM_IOS
  if (!PrepareTargets(want_rw, want_rh)) return false;
  use_point_ = want_point;
#else
  const bool need_easu = want_fsr && (want_ow > want_rw || want_oh > want_rh);
  if (!ResizeRenderTargets(want_rw, want_rh, want_ow, want_oh, need_easu, want_fsr)) {
    rex::ui::Presenter::SetBypassXenosPm4(false);
    rex::ui::Presenter::SetScreenWatcherPaused(false);
    return false;
  }
  // Every submission, including an auxiliary-only pass, owns one ring slot.
  // A slow GPU must never grow SDL's buffer and descriptor pools without bound.
  const auto drain_start = NowNs();
  for (uint32_t i = 0; i < kAsyncReadbackSlots; ++i) {
    auto& slot = async_slots_[(next_slot_ + i) % kAsyncReadbackSlots];
    DrainCompletedSlot(slot, false);
    if (slot.fence) break;
  }
  if (async_slots_[next_slot_].fence) return false;
  drain_ns_ = NowNs() - drain_start;
  // Retire old levels without scanning the atlas cache on every draw.
  if (frame_counter_ % 120 == 0) {
    std::erase_if(tex_cache_, [&](const auto& pair) {
      if (frame_counter_ - pair.second.last_used_frame < 300) return false;
      if (pair.second.texture) SDL_ReleaseGPUTexture(device_, pair.second.texture);
      return true;
    });
  }
  // Claim the frame before the guest submits its first PM4 draw.
  rex::ui::Presenter::SetBypassXenosPm4(true);
#endif

  // Invalidate cached textures immediately if Art Pack (PS4 1080p HD <-> Xbox 360) toggled live.
  const uint64_t hd_gen = peggle2::hd::GetHdTexturePack().GetGeneration();
  if (hd_gen != last_hd_generation_) {
    ClearTextureCache();
    last_hd_generation_ = hd_gen;
  }

  const uint32_t hz = GetActiveTargetFps();
  present_phase_ += hz && hz < 60 ? hz : 60;
  present_main_ = present_phase_ >= 60;
  if (present_main_) present_phase_ -= 60;
  frame_open_ = true;
  clear_color_[0] = clear_r;
  clear_color_[1] = clear_g;
  clear_color_[2] = clear_b;
  clear_color_[3] = clear_a;
  frame_pass1_draws_ = 0;
  frame_fallback_draws_ = 0;
  frame_uploaded_const_bytes_ = 0;
  frame_cpu_ns_ = 0;
#if REX_PLATFORM_IOS
  texture_cpu_ms.store(float(texture_ns) * 1e-6f, std::memory_order_relaxed);
#endif
  texture_ns = 0;
  queued_draws_.clear();
  resolved_job_count_ = 0;
  queued_draws_.reserve(512);
#if !REX_PLATFORM_IOS
  staging_vb_.reserve(512 * 1024);
  staging_ib_.reserve(128 * 1024);
#endif
  staging_consts_.reserve(512 * (sizeof(Pass1VSConst) + sizeof(Pass1PSConst)));
  for (auto& s : ui_surfaces_) {
    s.draws.clear();
    s.source = 0;
    s.has_clear = false;
  }
  staging_vb_.clear();
  staging_ib_.clear();
  staging_consts_.clear();
  tex_upload_staging_.clear();
  pending_tex_uploads_.clear();

  current_viewport_ = Viewport{0.0f, 0.0f, float(target_width_), float(target_height_),
                                      0.0f, 1.0f};
  current_scissor_ = Scissor{0, 0, int(target_width_), int(target_height_)};
  ++frame_counter_;
  return true;
}

void NativeRenderer::SetViewport(float x, float y, float w, float h, float min_z, float max_z) {
  const float sx = float(target_width_) / 1280.0f;
  const float sy = float(target_height_) / 720.0f;
  const float fw = float(target_width_);
  const float fh = float(target_height_);
  current_viewport_.x = std::clamp(x * sx, 0.0f, fw);
  current_viewport_.y = std::clamp(y * sy, 0.0f, fh);
  const float scaled_w = (w > 1.0f) ? (w * sx) : fw;
  const float scaled_h = (h > 1.0f) ? (h * sy) : fh;
  current_viewport_.w = std::clamp(scaled_w, 1.0f, std::max(1.0f, fw - current_viewport_.x));
  current_viewport_.h = std::clamp(scaled_h, 1.0f, std::max(1.0f, fh - current_viewport_.y));
  const float lo = std::isfinite(min_z) && std::isfinite(max_z)
                       ? std::clamp(std::min(min_z, max_z), 0.0f, 1.0f)
                       : 0.0f;
  const float hi = std::isfinite(min_z) && std::isfinite(max_z)
                       ? std::clamp(std::max(min_z, max_z), 0.0f, 1.0f)
                       : 1.0f;
  current_viewport_.min_depth = lo;
  current_viewport_.max_depth = (hi > lo + 1e-4f) ? hi : 1.0f;
#if REX_PLATFORM_IOS
  SetScissor(false, nullptr);
#endif
}

bool NativeRenderer::SetScissor(bool enabled, const int32_t rect[4]) noexcept {
  const auto& vp = current_viewport_;
  auto edge = [&](float limit, int idx, int size, float extent) {
    float v = limit;
    if (enabled) {
      const float scaled = float(rect[idx]) * size / extent;
      v = idx < 2 ? std::max(v, scaled) : std::min(v, scaled);
    }
    v = std::clamp(v, 0.f, float(size));
    return int(idx < 2 ? std::floor(v) : std::ceil(v));
  };
  const int x = edge(vp.x, 0, int(target_width_), 1280.f);
  const int y = edge(vp.y, 1, int(target_height_), 720.f);
  const int r = edge(vp.x + vp.w, 2, int(target_width_), 1280.f);
  const int b = edge(vp.y + vp.h, 3, int(target_height_), 720.f);
  current_scissor_ = {x, y, r - x, b - y};
  return r > x && b > y && (!enabled || (rect[2] > rect[0] && rect[3] > rect[1]));
}

bool NativeRenderer::EnqueueAuxDraw(std::vector<QueuedDraw>& dst_list, const UIVertex* vertices,
                                    uint32_t vertex_count, const void* indices,
                                    uint32_t index_count, bool indices_32bit,
                                    const Pass1VSConst& vs_const, const Pass1PSConst& ps_const,
                                    Texture* albedo_tex, UIBlendMode blend, bool clamp_uv,
                                    bool force_point_sampler, uint32_t guest_blend_control,
                                    uint32_t guest_color_mask) {
  if (!frame_open_ || !pipelines_ready() || !vertices || vertex_count == 0) {
    ++frame_fallback_draws_;
    return false;
  }
  const uint32_t vertex_bytes = vertex_count * sizeof(UIVertex);
  const uint32_t vb_align = static_cast<uint32_t>(staging_vb_.size());
  const uint32_t index_bytes = index_count * (indices_32bit ? 4u : 2u);
  const uint32_t ib_align = static_cast<uint32_t>((staging_ib_.size() + 3u) & ~3u);
  if (vb_align + vertex_bytes > kVertexBufferCapacity ||
      (indices && index_bytes > 0 && ib_align + index_bytes > kIndexBufferCapacity)) {
    ++frame_fallback_draws_;
    return false;
  }

  staging_vb_.resize(vb_align + vertex_bytes);
  std::memcpy(staging_vb_.data() + vb_align, vertices, vertex_bytes);

  uint32_t ib_offset = 0;
  const bool indexed = (indices != nullptr && index_count > 0);
  if (indexed) {
    staging_ib_.resize(ib_align + index_bytes);
    std::memcpy(staging_ib_.data() + ib_align, indices, index_bytes);
    ib_offset = ib_align;
  }

  const uint32_t vs_off = static_cast<uint32_t>(staging_consts_.size());
  const uint32_t ps_off = vs_off + sizeof(Pass1VSConst);

  QueuedDraw qd{};
  qd.vb_offset = vb_align;
  qd.ib_offset = ib_offset;
  qd.vertex_count = vertex_count;
  qd.index_count = indexed ? index_count : 0;
  qd.indexed = indexed;
  qd.indices_32bit = indices_32bit;
  qd.clamp_uv = clamp_uv;
#if REX_PLATFORM_IOS
  force_point_sampler |= use_point_;
#endif
  qd.force_point_sampler = force_point_sampler;
  qd.vs_const_offset = vs_off;
  qd.vs_const_size = sizeof(Pass1VSConst);
  qd.ps_const_offset = ps_off;
  qd.ps_const_size = sizeof(Pass1PSConst);
  qd.albedo_tex = albedo_tex ? albedo_tex : white_texture_;
  qd.ui_blend = blend;
  qd.guest_blend_control = guest_blend_control;
  qd.guest_color_mask = guest_color_mask;
  qd.viewport = current_viewport_;
  qd.scissor = current_scissor_;
  // Only concatenate complete, contiguous triangle lists in submission order.
  if (!dst_list.empty()) {
    auto& prev = dst_list.back();
    if (prev.indexed == indexed && prev.indices_32bit == indices_32bit &&
        prev.vb_offset + prev.vertex_count * sizeof(UIVertex) == vb_align &&
        (indexed ? (prev.index_count % 3 == 0 && index_count % 3 == 0 &&
                    prev.ib_offset + prev.index_count * (indices_32bit ? 4u : 2u) == ib_offset &&
                    (indices_32bit || prev.vertex_count + vertex_count <= 65536))
                 : (prev.vertex_count % 3 == 0 && vertex_count % 3 == 0)) &&
        prev.albedo_tex == qd.albedo_tex && prev.ui_blend == blend &&
        prev.clamp_uv == clamp_uv && prev.force_point_sampler == force_point_sampler &&
        prev.guest_blend_control == guest_blend_control && prev.guest_color_mask == guest_color_mask &&
        std::memcmp(&prev.viewport, &qd.viewport, sizeof(qd.viewport)) == 0 &&
        std::memcmp(&prev.scissor, &qd.scissor, sizeof(qd.scissor)) == 0 &&
        std::memcmp(staging_consts_.data() + prev.vs_const_offset, &vs_const, sizeof(vs_const)) == 0 &&
        std::memcmp(staging_consts_.data() + prev.ps_const_offset, &ps_const, sizeof(ps_const)) == 0) {
      if (indexed) {
        auto rebase = [&]<typename Index>() {
          for (uint32_t i = 0; i < index_count; ++i) {
            auto* p = staging_ib_.data() + ib_offset + i * sizeof(Index);
            Index v;
            std::memcpy(&v, p, sizeof(v));
            v = static_cast<Index>(v + prev.vertex_count);
            std::memcpy(p, &v, sizeof(v));
          }
        };
        if (indices_32bit) rebase.operator()<uint32_t>();
        else rebase.operator()<uint16_t>();
        prev.index_count += index_count;
      }
      prev.vertex_count += vertex_count;
      return true;
    }
  }
  staging_consts_.resize(ps_off + sizeof(Pass1PSConst));
  std::memcpy(staging_consts_.data() + vs_off, &vs_const, sizeof(Pass1VSConst));
  std::memcpy(staging_consts_.data() + ps_off, &ps_const, sizeof(Pass1PSConst));
  dst_list.push_back(qd);
  return true;
}

void NativeRenderer::SubmitUIDraw(const UIVertex* vertices, uint32_t vertex_count,
                                  const void* indices, uint32_t index_count, bool indices_32bit,
                                  const Pass1VSConst& vs_const, const Pass1PSConst& ps_const,
                                  Texture* albedo_tex, UIBlendMode blend, bool clamp_uv,
                                  bool force_point_sampler, uint32_t guest_blend_control,
                                  uint32_t guest_color_mask) {
  if (EnqueueAuxDraw(queued_draws_, vertices, vertex_count, indices, index_count, indices_32bit,
                     vs_const, ps_const, albedo_tex, blend, clamp_uv, force_point_sampler,
                     guest_blend_control, guest_color_mask)) {
    ++frame_pass1_draws_;
    frame_uploaded_const_bytes_ += sizeof(Pass1VSConst) + sizeof(Pass1PSConst);
  }
}

void NativeRenderer::ClearAuxUISurface(uint32_t target, float clear_r, float clear_g,
                                        float clear_b, float clear_a) noexcept {
  if (!target) return;
  UISurface* dst_surf = nullptr;
  for (auto& s : ui_surfaces_) {
    if (s.source == target) { dst_surf = &s; break; }
    if (!s.source && !dst_surf) dst_surf = &s;
  }
  if (!dst_surf) return;
  dst_surf->source = target;
  dst_surf->has_clear = true;
  dst_surf->clear_color[0] = clear_r;
  dst_surf->clear_color[1] = clear_g;
  dst_surf->clear_color[2] = clear_b;
  dst_surf->clear_color[3] = clear_a;
  dst_surf->draws.clear();
}

void NativeRenderer::RecordAuxUIDraw(uint32_t target, const UIVertex* vertices,
                                     uint32_t vertex_count, const void* indices,
                                     uint32_t index_count, bool indices_32bit,
                                     const Pass1VSConst& vs_const, const Pass1PSConst& ps_const,
                                     Texture* albedo_tex, UIBlendMode blend, bool clamp_uv,
                                     bool force_point_sampler, uint32_t guest_blend_control,
                                     uint32_t guest_color_mask) {
  if (!target) return;
  UISurface* dst_surf = nullptr;
  for (auto& s : ui_surfaces_) {
    if (s.source == target) { dst_surf = &s; break; }
    if (!s.source && !dst_surf) dst_surf = &s;
  }
  if (!dst_surf) return;
  dst_surf->source = target;
  EnqueueAuxDraw(dst_surf->draws, vertices, vertex_count, indices, index_count, indices_32bit,
                 vs_const, ps_const, albedo_tex, blend, clamp_uv, force_point_sampler,
                 guest_blend_control, guest_color_mask);
}

void NativeRenderer::CaptureUISurface(uint32_t target, uint32_t phys_base, uint32_t guest_w,
                                      uint32_t guest_h) noexcept {
  if (!device_ || !target || !phys_base || guest_w == 0u || guest_h == 0u ||
      guest_w > 4096u || guest_h > 4096u) {
    return;
  }
  UISurface* src_surf = nullptr;
  for (auto& s : ui_surfaces_) {
    if (s.source == target) {
      src_surf = &s;
      break;
    }
  }
  auto rt_it = resolved_surfaces_.find(phys_base);
  const bool need_init = (rt_it == resolved_surfaces_.end() || !rt_it->second.color_tex);
  if (!need_init && (!src_surf || (!src_surf->has_clear && src_surf->draws.empty()))) {
    return;
  }

  const uint32_t tex_w = std::clamp(
      static_cast<uint32_t>(std::lround(double(guest_w) * double(target_width_) / 1280.0)),
      1u, 4096u);
  const uint32_t tex_h = std::clamp(
      static_cast<uint32_t>(std::lround(double(guest_h) * double(target_height_) / 720.0)),
      1u, 4096u);
  ResolvedSurfaceTarget& rt = resolved_surfaces_[phys_base];
#if REX_PLATFORM_IOS
  if (!PrepareAux(rt, tex_w, tex_h)) return;
#else
  if (!rt.color_tex || !rt.depth_tex || rt.width != tex_w || rt.height != tex_h) {
    if (rt.color_tex) pending_release_textures_.push_back(rt.color_tex);
    if (rt.depth_tex) pending_release_textures_.push_back(rt.depth_tex);
    SDL_GPUTextureCreateInfo ci{};
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = tex_w;
    ci.height = tex_h;
    ci.layer_count_or_depth = 1;
    ci.num_levels = 1;
    ci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    rt.color_tex = SDL_CreateGPUTexture(device_, &ci);

    SDL_GPUTextureCreateInfo di{};
    di.type = SDL_GPU_TEXTURETYPE_2D;
    di.format = depth_format_;
    di.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    di.width = tex_w;
    di.height = tex_h;
    di.layer_count_or_depth = 1;
    di.num_levels = 1;
    di.sample_count = SDL_GPU_SAMPLECOUNT_1;
    rt.depth_tex = SDL_CreateGPUTexture(device_, &di);
    rt.width = (rt.color_tex && rt.depth_tex) ? tex_w : 0u;
    rt.height = (rt.color_tex && rt.depth_tex) ? tex_h : 0u;
    if (!rt.color_tex || !rt.depth_tex) return;
  }
#endif

  if (resolved_job_count_ == resolved_surface_jobs_.size()) resolved_surface_jobs_.emplace_back();
  auto& job = resolved_surface_jobs_[resolved_job_count_++];
  job.draws.clear();
  job.phys_base = phys_base;
  if (src_surf) {
    job.has_clear = src_surf->has_clear || need_init;
    std::memcpy(job.clear_color, src_surf->clear_color, sizeof(job.clear_color));
    job.draws.swap(src_surf->draws);
    src_surf->has_clear = false;
    src_surf->draws.clear();
  } else {
    job.has_clear = need_init;
  }
}

Texture* NativeRenderer::LookupResolvedSurfaceTexture(uint32_t phys_base) const noexcept {
  if (!phys_base) return nullptr;
  auto it = resolved_surfaces_.find(phys_base);
  return (it != resolved_surfaces_.end()) ? it->second.color_tex : nullptr;
}

Texture* NativeRenderer::ResolveOrUploadGuestTexture(const uint8_t* base,
                                                            uint32_t guest_tex_addr,
                                                            GuestTextureDebugInfo* out_info) {
  Texture* fallback = fallback_checker_tex_ ? fallback_checker_tex_ : white_texture_;
  if (!device_ || !base || guest_tex_addr < 0x10000u || guest_tex_addr >= 0xFFFFFF00u) {
    if (out_info) *out_info = GuestTextureDebugInfo{};
    return fallback;
  }
  const uint32_t phys_bias = (guest_tex_addr >= 0xE0000000u) ? 0x1000u : 0u;
  const uint8_t* tex_hdr = base + guest_tex_addr + phys_bias;
  uint32_t f[6]{};
  for (int i = 0; i < 6; ++i) {
    f[i] = Swap32(*reinterpret_cast<const uint32_t*>(tex_hdr + 28u + size_t(i) * 4u));
  }
  return ResolveOrUploadFetchConstant(base, f, out_info, guest_tex_addr);
}

Texture* NativeRenderer::ResolveOrUploadFetchConstant(const uint8_t* base,
                                                             const uint32_t f[6],
                                                             GuestTextureDebugInfo* out_info,
                                                             uint32_t guest_tex_addr) {
  struct TextureTimer {
    uint64_t start = NowNs();
    ~TextureTimer() { texture_ns += NowNs() - start; }
  } timer;
  Texture* fallback = fallback_checker_tex_ ? fallback_checker_tex_ : white_texture_;
  GuestTextureDebugInfo local_info{};
  local_info.guest_tex_addr = guest_tex_addr;
  if (!device_ || !base || !f) {
    if (out_info) *out_info = local_info;
    return fallback;
  }

  const uint32_t tiled = (f[0] >> 31) & 0x1u;
  const uint32_t pitch_px = ((f[0] >> 22) & 0x1FFu) << 5;
  const uint32_t data_fmt = f[1] & 0x3Fu;
  const uint32_t endian = (f[1] >> 6) & 0x3u;
  const uint32_t base_addr = f[1] & 0xFFFFF000u;
  const uint32_t width = (f[2] & 0x1FFFu) + 1u;
  const uint32_t height = ((f[2] >> 13) & 0x1FFFu) + 1u;
  const uint32_t dim = (f[5] >> 9) & 0x3u;
  const uint32_t swizzle = (f[3] >> 1) & 0xFFFu;
  local_info.base_addr = base_addr;
  local_info.data_fmt = data_fmt;
  local_info.width = width;
  local_info.height = height;
  local_info.tiled = tiled;
  local_info.pitch_px = pitch_px;
  local_info.endian = endian;
  local_info.dim = dim;

  if (dim != 1u || base_addr == 0u || width == 0u || height == 0u || width > 4096u ||
      height > 4096u || CanonicalTextureFormat(data_fmt) == 0xFFFFFFFFu) {
    if (out_info) *out_info = local_info;
    return fallback;
  }

  uint32_t phys_offset = 0u;
  const uint8_t* guest_pixels = GuestGpuPhysicalLocal(base, base_addr, &phys_offset);
  const size_t avail_bytes = (phys_offset < 0x20000000u) ? (0x20000000u - phys_offset) : 0u;
  // Include large tiled atlases when checking for guest address reuse.
  const size_t hash_bytes = EstimateLinearTextureBytes(width, height, data_fmt, pitch_px, avail_bytes);

  const uint32_t f0_flags = ((f[0] >> 2) & 0xFFu) | (((f[3] >> 13) & 0x3Fu) << 8);
  const GuestTextureKey key{base_addr, width, height, data_fmt, tiled, pitch_px, swizzle, endian,
                            f0_flags};

  auto upload_rgba_to_gpu = [&](uint32_t tw, uint32_t th, bool gen_mips,
                                float& stat_luma, float& stat_chroma, bool& stat_mono) -> Texture* {
    ComputeStatsOnRgba8(tex_decode_scratch_, tw, th, stat_luma, stat_chroma, stat_mono);
#if REX_PLATFORM_IOS
    return UploadTexture(tw, th, tex_decode_scratch_);
#else
    const uint32_t mip_levels = MipCountForSize(tw, th, gen_mips);
    SDL_GPUTextureCreateInfo tci{};
    tci.type = SDL_GPU_TEXTURETYPE_2D;
    tci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    tci.usage = gen_mips ? (SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)
                         : SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tci.width = tw;
    tci.height = th;
    tci.layer_count_or_depth = 1;
    tci.num_levels = mip_levels;
    tci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    Texture* tex = SDL_CreateGPUTexture(device_, &tci);
    if (!tex) return nullptr;
    const uint32_t aligned_off = static_cast<uint32_t>((tex_upload_staging_.size() + 15u) & ~15u);
    const uint32_t byte_size = static_cast<uint32_t>(tex_decode_scratch_.size());
    tex_upload_staging_.resize(aligned_off + byte_size);
    std::memcpy(tex_upload_staging_.data() + aligned_off, tex_decode_scratch_.data(), byte_size);
    pending_tex_uploads_.push_back(PendingTexUpload{tex, tw, th, aligned_off, gen_mips});
    return tex;
#endif
  };

  auto upload_bc = [&](const uint8_t* data, uint32_t w, uint32_t h, bool bc1,
                       float& luma, float& chroma, bool& mono) -> Texture* {
    const unsigned stride = bc1 ? 8 : 16;
#if REX_PLATFORM_IOS
    Texture* tex = UploadBC(data, w, h, bc1);
    if (!tex) return nullptr;
#else
    const auto format = bc1 ? SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM : SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
    if (!SDL_GPUTextureSupportsFormat(device_, format, SDL_GPU_TEXTURETYPE_2D,
                                      SDL_GPU_TEXTUREUSAGE_SAMPLER)) return nullptr;
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = w;
    info.height = h;
    info.layer_count_or_depth = info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    Texture* tex = SDL_CreateGPUTexture(device_, &info);
    if (!tex) return nullptr;
    const size_t bytes = size_t(w / 4) * (h / 4) * stride;
    const auto offset = static_cast<uint32_t>((tex_upload_staging_.size() + 15u) & ~15u);
    tex_upload_staging_.resize(offset + bytes);
    std::memcpy(tex_upload_staging_.data() + offset, data, bytes);
    pending_tex_uploads_.push_back({tex, w, h, offset, false});
#endif
    // Preserve the shader's monochrome test with the same sparse sample grid.
    std::vector<uint8_t> samples, block;
    const uint32_t sx = std::max(1u, w / 16), sy = std::max(1u, h / 16);
    for (uint32_t y = 0; y < h; y += sy) {
      for (uint32_t x = 0; x < w; x += sx) {
        const size_t index = size_t(y / 4) * (w / 4) + x / 4;
        DecodeGuestTextureRgba8(data + index * stride, stride, 4, 4, bc1 ? 18 : 20,
                                false, 4, 0, 0x688u << 1, block);
        const auto p = block.begin() + ((y % 4) * 4 + x % 4) * 4;
        samples.insert(samples.end(), p, p + 4);
      }
    }
    ComputeStatsOnRgba8(samples, (w + sx - 1) / sx, (h + sy - 1) / sy, luma, chroma, mono);
    return tex;
  };

  auto upload_hd = [&](const peggle2::hd::DecodedTexture& atlas, float& luma, float& chroma,
                       bool& mono) -> Texture* {
#if REX_PLATFORM_IOS
    if (SupportsBC() && atlas.hd_width % 4 == 0 && atlas.hd_height % 4 == 0 &&
        atlas.data.size() >= size_t(atlas.hd_width) * atlas.hd_height) {
      if (Texture* tex = upload_bc(atlas.data.data(), atlas.hd_width, atlas.hd_height,
                                   false, luma, chroma, mono)) return tex;
    }
    if (!atlas.rgba.empty()) {
      ComputeStatsOnRgba8(atlas.rgba, atlas.hd_width, atlas.hd_height, luma, chroma, mono);
      return UploadTexture(atlas.hd_width, atlas.hd_height, atlas.rgba);
    }
    return nullptr;  // Only the HD worker expands BC3 on iOS.
#else
    const uint32_t w = atlas.hd_width, h = atlas.hd_height;
    const size_t bytes = size_t((w + 3) / 4) * ((h + 3) / 4) * 16;
    if (atlas.data.size() < bytes) return nullptr;
    if (w % 4 == 0 && h % 4 == 0) {
      if (Texture* tex = upload_bc(atlas.data.data(), w, h, false, luma, chroma, mono)) return tex;
    }
    DecodeTightBc3Rgba8(atlas.data.data(), atlas.hd_width, atlas.hd_height, tex_decode_scratch_);
    return upload_rgba_to_gpu(atlas.hd_width, atlas.hd_height, true, luma, chroma, mono);
#endif
  };

  auto& hd_pack = peggle2::hd::GetHdTexturePack();
  const uint64_t hd_sig =
      (hd_pack.GetGeneration() << 1) |
      uint64_t((hd_pack.IsAvailable() && hd_pack.IsEnabled()) ? 1u : 0u);
  if (last_hd_sig_ != 0u && hd_sig != last_hd_sig_) {
    ClearTextureCache();
  }
  last_hd_sig_ = hd_sig;

  auto it = tex_cache_.find(key);
  if (it != tex_cache_.end() && hash_bytes && guest_pixels &&
      it->second.last_checked_frame != frame_counter_) {
    it->second.last_checked_frame = frame_counter_;
    const uint64_t h = ComputeFastSampleHash(guest_pixels, hash_bytes);
    if (h != it->second.content_hash) {
#if !REX_PLATFORM_IOS
      const bool can_update_in_place =
        !tiled && !it->second.compressed && !it->second.hd_upgraded && it->second.hd_pending_key == 0u &&
          !it->second.failed && it->second.texture &&
          (!hd_pack.IsAvailable() || !hd_pack.IsEnabled() || data_fmt != 20u);
      if (can_update_in_place &&
          DecodeGuestTextureRgba8(guest_pixels, avail_bytes, width, height, data_fmt, false,
                                  pitch_px, endian, f[3], tex_decode_scratch_)) {
        const uint32_t aligned_off =
            static_cast<uint32_t>((tex_upload_staging_.size() + 15u) & ~15u);
        const uint32_t byte_size = static_cast<uint32_t>(tex_decode_scratch_.size());
        tex_upload_staging_.resize(aligned_off + byte_size);
        std::memcpy(tex_upload_staging_.data() + aligned_off, tex_decode_scratch_.data(),
                    byte_size);
        pending_tex_uploads_.push_back(
            PendingTexUpload{it->second.texture, width, height, aligned_off, false});
        ComputeStatsOnRgba8(tex_decode_scratch_, width, height, it->second.avg_luma,
                            it->second.avg_chroma, it->second.is_monochrome);
        it->second.content_hash = h;
      } else
#endif
      {
        if (it->second.texture) pending_release_textures_.push_back(it->second.texture);
        tex_cache_.erase(it);
        it = tex_cache_.end();
      }
    }
  }

  if (it != tex_cache_.end()) {
    const bool poll_hd = it->second.last_used_frame != frame_counter_;
    it->second.last_used_frame = frame_counter_;
    if (it->second.failed) {
      if (out_info) *out_info = local_info;
      return fallback;
    }
    // Check non-blocking HD background decode completion for previously kPending entries.
    if (poll_hd && it->second.hd_pending_key != 0u && !it->second.hd_upgraded &&
        hd_pack.IsAvailable() && hd_pack.IsEnabled()) {
      std::shared_ptr<const peggle2::hd::DecodedTexture> hd_tex;
      if (hd_pack.AcquireDecodedByKey(it->second.hd_pending_key, it->second.hd_guest_w,
                                      it->second.hd_guest_h, hd_tex) ==
              peggle2::hd::LookupStatus::kReady &&
          hd_tex && !hd_tex->data.empty() && hd_tex->hd_width > 0 && hd_tex->hd_height > 0) {
        float sl = 0, sc = 0;
        bool sm = false;
        if (Texture* new_tex = upload_hd(*hd_tex, sl, sc, sm)) {
          if (it->second.texture) pending_release_textures_.push_back(it->second.texture);
          it->second.texture = new_tex;
          it->second.width = hd_tex->hd_width;
          it->second.height = hd_tex->hd_height;
          it->second.avg_luma = sl;
          it->second.avg_chroma = sc;
          it->second.is_monochrome = sm;
          it->second.hd_upgraded = true;
          it->second.hd_pending_key = 0;
          if (IsTexDiagEnabled()) {
            REXLOG_INFO(
                "[NativeDiag][TexUpgrade] f={} base=0x{:08X} {}x{} -> hd={}x{} key=0x{:016X} luma={:.3f} chroma={:.3f}",
                frame_counter_, base_addr, width, height, hd_tex->hd_width, hd_tex->hd_height,
                hd_tex->key, sl, sc);
          }
        }
      }
    }
    local_info.avg_luma = it->second.avg_luma;
    local_info.avg_chroma = it->second.avg_chroma;
    local_info.is_monochrome = it->second.is_monochrome;
    local_info.decoded_ok = it->second.texture != nullptr;
    if (out_info) *out_info = local_info;
    return it->second.texture ? it->second.texture : fallback;
  }

  // Non-blocking query into Magical Masters 1080p HD Pack for linear BC3 UI/level textures.
  uint64_t hd_pending_key = 0;
  if (!tiled && data_fmt == 20u && endian == 0u && width >= 64u && height >= 64u &&
      guest_pixels && hd_pack.IsAvailable() && hd_pack.IsEnabled()) {
    const uint32_t blocks_x = (width + 3u) / 4u;
    const uint32_t blocks_y = (height + 3u) / 4u;
    const uint32_t pitch_blocks = pitch_px >> 2;
    const uint32_t row_blocks = std::max(pitch_blocks, blocks_x);
    const uint32_t row_pitch_bytes = row_blocks * 16u;
    const size_t extent_bytes =
        size_t(row_pitch_bytes) * (blocks_y - 1u) + size_t(blocks_x) * 16u;
    if (extent_bytes <= avail_bytes) {
      std::shared_ptr<const peggle2::hd::DecodedTexture> hd_tex;
      rex::graphics::HostTextureOverrideInfo hd_info{};
      const auto st = hd_pack.AcquireDecoded(width, height, row_pitch_bytes, 20u, guest_pixels,
                                             extent_bytes, hd_tex, &hd_info);
      if (st == peggle2::hd::LookupStatus::kReady && hd_tex && !hd_tex->data.empty() &&
          hd_tex->hd_width > 0 && hd_tex->hd_height > 0) {
        float sl = 0, sc = 0;
        bool sm = false;
        if (Texture* tex = upload_hd(*hd_tex, sl, sc, sm)) {
          CachedGuestTexture entry{};
          entry.texture = tex;
          entry.last_used_frame = frame_counter_;
          entry.last_checked_frame = frame_counter_;
          entry.width = hd_tex->hd_width;
          entry.height = hd_tex->hd_height;
          entry.hd_upgraded = true;
          entry.avg_luma = sl;
          entry.avg_chroma = sc;
          entry.is_monochrome = sm;
          entry.content_hash = ComputeFastSampleHash(guest_pixels, hash_bytes);
          tex_cache_.emplace(key, entry);
          if (IsTexDiagEnabled()) {
            REXLOG_INFO(
                "[NativeDiag][TexHdReady] f={} base=0x{:08X} {}x{} -> hd={}x{} key=0x{:016X} luma={:.3f} chroma={:.3f}",
                frame_counter_, base_addr, width, height, hd_tex->hd_width, hd_tex->hd_height,
                hd_tex->key, sl, sc);
          }
          local_info.avg_luma = sl;
          local_info.avg_chroma = sc;
          local_info.is_monochrome = sm;
          local_info.decoded_ok = true;
          if (out_info) *out_info = local_info;
          return tex;
        }
      } else if (st == peggle2::hd::LookupStatus::kPending && hd_info.pack_key != 0) {
        hd_pending_key = hd_info.pack_key;
      }
    }
  }

  const bool is_pow2 = (width >= 64u) && (height >= 64u) && ((width & (width - 1u)) == 0u) &&
                       ((height & (height - 1u)) == 0u);
  const bool gen_mips = (tiled != 0u) && is_pow2;
  // Keep RGBA for channel remaps and desktop textures requiring generated mips.
  const bool bc1 = data_fmt == 18;
  bool compressed = (bc1 || data_fmt == 20) && swizzle == 0x688 && !(width % 4 || height % 4);
#if REX_PLATFORM_IOS
  compressed = compressed && SupportsBC();
#else
  compressed = compressed && !gen_mips;
#endif
  auto decode = [&](bool blocks) {
    return DecodeGuestTextureRgba8(guest_pixels, avail_bytes, width, height, data_fmt, tiled != 0u,
                                   pitch_px, endian, f[3], tex_decode_scratch_, blocks);
  };
  const bool decoded = decode(compressed);
  if (!decoded) {
    CachedGuestTexture fail_entry{};
    fail_entry.last_used_frame = frame_counter_;
    fail_entry.failed = true;
    tex_cache_.emplace(key, fail_entry);
    if (out_info) *out_info = local_info;
    return fallback;
  }

  float sl = 0, sc = 0;
  bool sm = false;
  Texture* tex = nullptr;
  if (compressed) {
    tex = upload_bc(tex_decode_scratch_.data(), width, height, bc1, sl, sc, sm);
    if (!tex) {
      compressed = false;
      if (!decode(false)) return fallback;
    }
  }
  if (!tex) tex = upload_rgba_to_gpu(width, height, gen_mips, sl, sc, sm);
  if (!tex) {
    CachedGuestTexture fail_entry{};
    fail_entry.last_used_frame = frame_counter_;
    fail_entry.failed = true;
    tex_cache_.emplace(key, fail_entry);
    if (out_info) *out_info = local_info;
    return fallback;
  }

  CachedGuestTexture entry{};
  entry.texture = tex;
  entry.last_used_frame = frame_counter_;
  entry.last_checked_frame = frame_counter_;
  entry.width = width;
  entry.height = height;
  entry.avg_luma = sl;
  entry.avg_chroma = sc;
  entry.is_monochrome = sm;
  entry.compressed = compressed;
  entry.hd_pending_key = hd_pending_key;
  entry.hd_guest_w = width;
  entry.hd_guest_h = height;
  entry.content_hash = ComputeFastSampleHash(guest_pixels, hash_bytes);
  tex_cache_.emplace(key, entry);
  if (IsTexDiagEnabled()) {
    REXLOG_INFO(
        "[NativeDiag][TexCreate] f={} base=0x{:08X} {}x{} fmt={} tiled={} p={} end={} swz=0x{:X} pend=0x{:016X} luma={:.3f} chroma={:.3f}",
        frame_counter_, base_addr, width, height, data_fmt, tiled, pitch_px, endian, swizzle,
        hd_pending_key, sl, sc);
  }
  local_info.avg_luma = sl;
  local_info.avg_chroma = sc;
  local_info.is_monochrome = sm;
  local_info.decoded_ok = true;
  if (out_info) *out_info = local_info;
  return tex;
}

Texture* NativeRenderer::ResolveOrUploadBinkYCbCr(const uint8_t* base,
                                                         const uint32_t fetch_y[6],
                                                         const uint32_t fetch_cr[6],
                                                         const uint32_t fetch_cb[6],
                                                         const uint32_t* fetch_a) {
  if (!device_ || !base || !fetch_y || !fetch_cr || !fetch_cb) return nullptr;
  const uint32_t w = (fetch_y[2] & 0x1FFFu) + 1u;
  const uint32_t h = ((fetch_y[2] >> 13) & 0x1FFFu) + 1u;
  const uint32_t cw = (fetch_cr[2] & 0x1FFFu) + 1u;
  const uint32_t ch = ((fetch_cr[2] >> 13) & 0x1FFFu) + 1u;
  const uint32_t cbw = (fetch_cb[2] & 0x1FFFu) + 1u;
  const uint32_t cbh = ((fetch_cb[2] >> 13) & 0x1FFFu) + 1u;
  if (w < 64u || h < 64u || w > 2048u || h > 2048u || cw != (w >> 1) || ch != (h >> 1) ||
      cbw != cw || cbh != ch) {
    return nullptr;
  }

  const uint32_t y_base = fetch_y[1] & 0xFFFFF000u;
  const uint32_t cr_base = fetch_cr[1] & 0xFFFFF000u;
  const uint32_t cb_base = fetch_cb[1] & 0xFFFFF000u;
  if (y_base == 0u || cr_base == 0u || cb_base == 0u || y_base == cr_base ||
      y_base == cb_base || cr_base == cb_base) {
    return nullptr;
  }

  const uint64_t key = (static_cast<uint64_t>(y_base) << 32) ^
                       (static_cast<uint64_t>(cr_base) << 16) ^ static_cast<uint64_t>(cb_base) ^
                       (static_cast<uint64_t>(w) << 12) ^ static_cast<uint64_t>(h);
  if (bink_tex_ && bink_w_ == w && bink_h_ == h &&
      bink_last_frame_id_ == frame_counter_ && bink_last_key_ == key) {
    return bink_tex_;
  }

  auto decode_k8_plane = [&](const uint32_t f[6], uint32_t pw, uint32_t ph,
                             std::vector<uint8_t>& out) -> bool {
    if (CanonicalTextureFormat(f[1] & 0x3Fu) != 2u) return false;
    uint32_t phys_offset = 0u;
    const uint8_t* src = GuestGpuPhysicalLocal(base, f[1] & 0xFFFFF000u, &phys_offset);
    const size_t avail = (phys_offset < 0x20000000u) ? (0x20000000u - phys_offset) : 0u;
    if (!src || avail < size_t(pw) * size_t(ph)) return false;

    const bool tiled = ((f[0] >> 31) & 1u) != 0u;
    const uint32_t pitch_px = ((f[0] >> 22) & 0x1FFu) << 5;
    const uint32_t raw_pitch = std::max(pw, pitch_px);
    out.resize(size_t(pw) * size_t(ph));

    if (!tiled) {
      uint32_t row_pitch = AlignUpU32(raw_pitch, 256u);
      if ((size_t(ph - 1u) * row_pitch + pw) > avail) {
        row_pitch = raw_pitch;
        if ((size_t(ph - 1u) * row_pitch + pw) > avail) return false;
      }
      if (row_pitch == pw) {
        std::memcpy(out.data(), src, size_t(pw) * size_t(ph));
      } else {
        for (uint32_t y = 0; y < ph; ++y) {
          std::memcpy(out.data() + size_t(y) * pw, src + size_t(y) * row_pitch, pw);
        }
      }
      return true;
    }

    const uint32_t tiled_pitch = AlignUpU32(raw_pitch, 32u);
    for (uint32_t y = 0; y < ph; ++y) {
      uint8_t* dst_row = out.data() + size_t(y) * pw;
      for (uint32_t x = 0; x < pw; ++x) {
        const size_t off = GetTiledByteOffset2D(x, y, tiled_pitch, 0u);
        if (off >= avail) return false;
        dst_row[x] = src[off];
      }
    }
    return true;
  };

  if (!decode_k8_plane(fetch_y, w, h, bink_y_) || !decode_k8_plane(fetch_cr, cw, ch, bink_cr_) ||
      !decode_k8_plane(fetch_cb, cbw, cbh, bink_cb_)) {
    return nullptr;
  }

  bool any_nonzero_chroma = false;
  for (size_t i = 0u; i < 16u && !bink_cr_.empty(); ++i) {
    const size_t idx = (i * (bink_cr_.size() - 1u)) / 15u;
    if (bink_cr_[idx] != 0u || bink_cb_[idx] != 0u) {
      any_nonzero_chroma = true;
      break;
    }
  }
  if (!any_nonzero_chroma) return nullptr;

  bool has_alpha = false;
  if (fetch_a != nullptr) {
    const uint32_t aw = (fetch_a[2] & 0x1FFFu) + 1u;
    const uint32_t ah = ((fetch_a[2] >> 13) & 0x1FFFu) + 1u;
    const uint32_t abase = fetch_a[1] & 0xFFFFF000u;
    if (aw == w && ah == h && abase != 0u && abase != y_base && abase != cr_base &&
        abase != cb_base) {
      has_alpha = decode_k8_plane(fetch_a, w, h, bink_a_);
    }
  }

#if REX_PLATFORM_IOS
  bink_tex_ = UploadVideo(w, h, has_alpha);
  bink_w_ = w;
  bink_h_ = h;
#else
  bink_rgba_.resize(size_t(w) * size_t(h) * 4u);
  uint8_t* dst = bink_rgba_.data();
  for (uint32_t y = 0; y < h; ++y) {
    const uint8_t* y_row = bink_y_.data() + size_t(y) * w;
    const uint8_t* cr_row = bink_cr_.data() + size_t(y >> 1) * cw;
    const uint8_t* cb_row = bink_cb_.data() + size_t(y >> 1) * cw;
    const uint8_t* a_row = has_alpha ? (bink_a_.data() + size_t(y) * w) : nullptr;
    for (uint32_t x = 0; x < w; ++x) {
      const uint8_t y_byte = y_row[x];
      const uint8_t cr_byte = cr_row[x >> 1];
      const uint8_t cb_byte = cb_row[x >> 1];
      const size_t out_i = (size_t(y) * w + x) * 4u;
      if (y_byte == 0u && cr_byte == 0u && cb_byte == 0u) {
        dst[out_i + 0u] = 0u;
        dst[out_i + 1u] = 0u;
        dst[out_i + 2u] = 0u;
        dst[out_i + 3u] = a_row ? a_row[x] : 255u;
        continue;
      }
      const bool zero_chroma = (cr_byte < 8u && cb_byte < 8u);
      const float yf = 1.1641f * (static_cast<float>(y_byte) - 16.0f);
      const float cr = zero_chroma ? 0.0f : (static_cast<float>(cr_byte) - 128.0f);
      const float cb = zero_chroma ? 0.0f : (static_cast<float>(cb_byte) - 128.0f);
      dst[out_i + 0u] = static_cast<uint8_t>(std::clamp(static_cast<int>(yf + 1.5958f * cr), 0, 255));
      dst[out_i + 1u] = static_cast<uint8_t>(
          std::clamp(static_cast<int>(yf - 0.8135f * cr - 0.3914f * cb), 0, 255));
      dst[out_i + 2u] = static_cast<uint8_t>(std::clamp(static_cast<int>(yf + 2.0178f * cb), 0, 255));
      dst[out_i + 3u] = a_row ? a_row[x] : 255u;
    }
  }

  if (!bink_tex_ || bink_w_ != w || bink_h_ != h) {
    if (bink_tex_) {
      pending_release_textures_.push_back(bink_tex_);
      bink_tex_ = nullptr;
    }
    SDL_GPUTextureCreateInfo bci{};
    bci.type = SDL_GPU_TEXTURETYPE_2D;
    bci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    bci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    bci.width = w;
    bci.height = h;
    bci.layer_count_or_depth = 1;
    bci.num_levels = 1;
    bci.sample_count = SDL_GPU_SAMPLECOUNT_1;
    bink_tex_ = SDL_CreateGPUTexture(device_, &bci);
    if (!bink_tex_) {
      bink_w_ = 0u;
      bink_h_ = 0u;
      return nullptr;
    }
    bink_w_ = w;
    bink_h_ = h;
  }

  const uint32_t aligned_off = static_cast<uint32_t>((tex_upload_staging_.size() + 15u) & ~15u);
  const uint32_t byte_size = static_cast<uint32_t>(bink_rgba_.size());
  tex_upload_staging_.resize(aligned_off + byte_size);
  std::memcpy(tex_upload_staging_.data() + aligned_off, bink_rgba_.data(), byte_size);
  pending_tex_uploads_.push_back(PendingTexUpload{bink_tex_, w, h, aligned_off, false});
#endif
  bink_last_frame_id_ = frame_counter_;
  bink_last_key_ = key;
  return bink_tex_;
}

#if !REX_PLATFORM_IOS
void NativeRenderer::DrainCompletedSlot(AsyncFrameSlot& slot, bool wait) {
  if (!slot.fence) return;
  if (wait) {
    SDL_WaitForGPUFences(device_, true, &slot.fence, 1);
  } else if (!SDL_QueryGPUFence(device_, slot.fence)) {
    return;
  }

  SDL_ReleaseGPUFence(device_, slot.fence);
  slot.fence = nullptr;
  if (!slot.has_download || !slot.download_tb || slot.width == 0 || slot.height == 0) {
    slot.has_download = false;
    return;
  }

  const size_t total_bytes = size_t(slot.width) * size_t(slot.height) * 4u;
  if (const void* mapped = SDL_MapGPUTransferBuffer(device_, slot.download_tb, false)) {
    {
      std::lock_guard<std::mutex> lock(latest_frame_mutex_);
      latest_rgba8_.resize(total_bytes);
      // ImGui blends the preview with SRC_ALPHA. Guest destination alpha is
      // scratch state for game draws, not coverage of the finished frame.
      // Publish opaque RGBA like RCAS, leaving render targets untouched.
      const auto* src = static_cast<const uint8_t*>(mapped);
      auto* dst = latest_rgba8_.data();
      for (size_t i = 0; i < total_bytes; i += 4) {
        dst[i] = src[i];
        dst[i + 1] = src[i + 1];
        dst[i + 2] = src[i + 2];
        dst[i + 3] = 255;
      }
      latest_w_ = slot.width;
      latest_h_ = slot.height;
      ++latest_seq_;
    }

    // Feed ScreenWatcher 320x180 [R, G, B, Luma] directly from mapped download without a 2nd readback.
    // The full download also feeds the preview. Only the thumbnail is optional.
    if (!rex_monitor::IsInGameplay() || rex_monitor::GetCurrentScreenId() != SCREEN_GAMEPLAY ||
        (frame_counter_ % 6u) == 0) {
      constexpr uint32_t kSwW = 320u;
      constexpr uint32_t kSwH = 180u;
      sw_rgbl_.resize(size_t(kSwW) * kSwH * 4u);
      const uint8_t* src = static_cast<const uint8_t*>(mapped);
      uint8_t* dst = sw_rgbl_.data();
      for (uint32_t y = 0; y < kSwH; ++y) {
        const uint32_t sy = (y * slot.height) / kSwH;
        const uint8_t* srow = src + size_t(sy) * slot.width * 4u;
        for (uint32_t x = 0; x < kSwW; ++x) {
          const uint32_t sx = (x * slot.width) / kSwW;
          const uint8_t* px = srow + size_t(sx) * 4u;
          const uint8_t r = px[0], g = px[1], b = px[2];
          dst[0] = r;
          dst[1] = g;
          dst[2] = b;
          dst[3] = static_cast<uint8_t>((77u * r + 150u * g + 29u * b) >> 8);
          dst += 4;
        }
      }
      rex::ui::Presenter::UpdateScreenWatcherFrame(sw_rgbl_.data(), kSwW, kSwH, NowMs());
    }
    SDL_UnmapGPUTransferBuffer(device_, slot.download_tb);
  }
  slot.has_download = false;
}

void NativeRenderer::RenderDrawListToPass(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* rp,
                                            const std::vector<QueuedDraw>& draws, uint32_t pass_w,
                                            uint32_t pass_h) {
  SDL_GPUGraphicsPipeline* bound_pipe = nullptr;
  Texture* bound_tex = nullptr;
  SDL_GPUSampler* bound_smp = nullptr;
  const QueuedDraw* previous = nullptr;
  SDL_GPUViewport bound_vp{};
  SDL_Rect bound_scissor{};
  bool has_vp = false;

  const int tex_opt = g_tex_upscale_opt.load(std::memory_order_relaxed);
  const bool global_point = (tex_opt == 3);
  const float fw = float(pass_w);
  const float fh = float(pass_h);

  s_submitted_ui_draws.fetch_add(static_cast<unsigned>(draws.size()), std::memory_order_relaxed);
  for (const auto& d : draws) {
    SDL_GPUGraphicsPipeline* want_pipe = nullptr;
    if (d.guest_blend_control != 0u || (d.guest_color_mask & 0xFu) != 0xFu) {
      want_pipe = GuestUIPipeline(d.guest_blend_control, d.guest_color_mask & 0xFu);
    }
    if (!want_pipe) {
      const size_t idx = std::min<size_t>(static_cast<size_t>(d.ui_blend),
                                          pipe_pass1_ui_.size() - 1u);
      want_pipe = pipe_pass1_ui_[idx];
    }
    if (!want_pipe) continue;
    if (want_pipe != bound_pipe) {
      SDL_BindGPUGraphicsPipeline(rp, want_pipe);
      bound_pipe = want_pipe;
    }

    Texture* want_tex = d.albedo_tex ? d.albedo_tex : white_texture_;
    const bool use_point = global_point || d.force_point_sampler;
    SDL_GPUSampler* want_smp = d.clamp_uv
        ? (use_point ? point_sampler_ : linear_sampler_)
        : (use_point ? point_wrap_sampler_ : linear_wrap_sampler_);
    if (want_tex && want_smp && (want_tex != bound_tex || want_smp != bound_smp)) {
      SDL_GPUTextureSamplerBinding bind{want_tex, want_smp};
      SDL_BindGPUFragmentSamplers(rp, 0, &bind, 1);
      bound_tex = want_tex;
      bound_smp = want_smp;
    }

    SDL_Rect sc = d.scissor;
    sc.x = std::clamp(sc.x, 0, int(pass_w));
    sc.y = std::clamp(sc.y, 0, int(pass_h));
    sc.w = std::clamp(sc.w, 0, int(pass_w) - sc.x);
    sc.h = std::clamp(sc.h, 0, int(pass_h) - sc.y);
    if (!has_vp || std::memcmp(&bound_scissor, &sc, sizeof(SDL_Rect)) != 0) {
      SDL_SetGPUScissor(rp, &sc);
      bound_scissor = sc;
    }

    SDL_GPUViewport vp = d.viewport;
    vp.x = std::clamp(vp.x, 0.0f, fw);
    vp.y = std::clamp(vp.y, 0.0f, fh);
    vp.w = std::clamp(vp.w, 1.0f, std::max(1.0f, fw - vp.x));
    vp.h = std::clamp(vp.h, 1.0f, std::max(1.0f, fh - vp.y));
    if (!has_vp || std::memcmp(&bound_vp, &vp, sizeof(bound_vp)) != 0) {
      SDL_SetGPUViewport(rp, &vp);
      bound_vp = vp;
      has_vp = true;
    }

    if (!previous) {
      SDL_GPUBufferBinding vbb{vertex_buffer_, 0};
      SDL_BindGPUVertexBuffers(rp, 0, &vbb, 1);
    }
    const auto* constants = staging_consts_.data();
    if (!previous || std::memcmp(constants + previous->vs_const_offset,
                                 constants + d.vs_const_offset, d.vs_const_size) != 0)
      SDL_PushGPUVertexUniformData(cmd, 0, constants + d.vs_const_offset, d.vs_const_size);
    if (!previous || std::memcmp(constants + previous->ps_const_offset,
                                 constants + d.ps_const_offset, d.ps_const_size) != 0)
      SDL_PushGPUFragmentUniformData(cmd, 0, constants + d.ps_const_offset, d.ps_const_size);
    previous = &d;
    const uint32_t first = d.vb_offset / sizeof(UIVertex);
    if (d.indexed) {
      SDL_GPUBufferBinding ibb{index_buffer_, d.ib_offset};
      SDL_BindGPUIndexBuffer(
          rp, &ibb,
          d.indices_32bit ? SDL_GPU_INDEXELEMENTSIZE_32BIT : SDL_GPU_INDEXELEMENTSIZE_16BIT);
      SDL_DrawGPUIndexedPrimitives(rp, d.index_count, 1, 0, static_cast<int32_t>(first), 0);
    } else {
      SDL_DrawGPUPrimitives(rp, d.vertex_count, 1, first, 0);
    }
  }
}

void NativeRenderer::EndFrameAndPresent() {
  if (!frame_open_) return;
  frame_open_ = false;
  if (!is_ready() || !offscreen_color_ || !offscreen_depth_) {
    queued_draws_.clear();
    FlushPendingTextureReleases();
    PublishTelemetry(true, true, false, "GPU device/pipelines not ready");
    rex::ui::Presenter::SetBypassXenosPm4(false);
    rex::ui::Presenter::SetScreenWatcherPaused(false);
    return;
  }

  const uint64_t submit_begin_ns = NowNs() - drain_ns_;
  static const bool profile = SDL_getenv("PEGGLE_NATIVE_PROFILE") != nullptr;
  // Main frame, UI draws, UI passes, uploads, hook CPU ms (includes texture),
  // texture CPU ms and SDL recording/submission CPU ms (includes readback).
  const auto log_frame = [&](bool presented) {
    if (!profile) return;
    size_t draws = presented ? queued_draws_.size() : 0;
    for (size_t i = 0; i < resolved_job_count_; ++i) draws += resolved_surface_jobs_[i].draws.size();
    std::printf("[NativeProfile] %u %zu %zu %zu %.4f %.4f %.4f\n", unsigned(presented),
                draws, resolved_job_count_ + presented, pending_tex_uploads_.size(),
                frame_cpu_ns_ * 1e-6, texture_ns * 1e-6, (NowNs() - submit_begin_ns) * 1e-6);
  };
  if (!present_main_ && !resolved_job_count_ && pending_tex_uploads_.empty()) {
    log_frame(false);
    FlushPendingTextureReleases();
    return;
  }
  auto* idle_slot = &async_slots_[next_slot_];
  auto fail_frame = [&](const char* reason) {
    init_failed_ = true;
    last_error_ = std::string(reason) + ": " + SDL_GetError();
    REXLOG_ERROR("[NativeRenderer] {}", last_error_);
    queued_draws_.clear();
    FlushPendingTextureReleases();
    PublishTelemetry(true, true, false, reason);
    rex::ui::Presenter::SetBypassXenosPm4(false);
    rex::ui::Presenter::SetScreenWatcherPaused(false);
    SetRendererMode(kRendererXenos);
  };

  const uint32_t vb_bytes = static_cast<uint32_t>(staging_vb_.size());
  const uint32_t ib_bytes = static_cast<uint32_t>(staging_ib_.size());
  if ((vb_bytes > 0 || ib_bytes > 0) && frame_upload_tb_) {
    if (void* mapped = SDL_MapGPUTransferBuffer(device_, frame_upload_tb_, true)) {
      if (vb_bytes > 0) std::memcpy(mapped, staging_vb_.data(), vb_bytes);
      if (ib_bytes > 0) {
        std::memcpy(static_cast<uint8_t*>(mapped) + kVertexBufferCapacity, staging_ib_.data(),
                    ib_bytes);
      }
      SDL_UnmapGPUTransferBuffer(device_, frame_upload_tb_);
    } else {
      return fail_frame("Geometry staging failed");
    }
  }

  if (!tex_upload_staging_.empty() &&
      EnsureTextureUploadBuffer(static_cast<uint32_t>(tex_upload_staging_.size()))) {
    if (void* mapped = SDL_MapGPUTransferBuffer(device_, tex_upload_tb_, true)) {
      std::memcpy(mapped, tex_upload_staging_.data(), tex_upload_staging_.size());
      SDL_UnmapGPUTransferBuffer(device_, tex_upload_tb_);
    } else {
      return fail_frame("Texture staging failed");
    }
  } else {
    if (!tex_upload_staging_.empty()) return fail_frame("Texture transfer allocation failed");
    pending_tex_uploads_.clear();
  }

  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
  if (!cmd) return fail_frame("SDL_AcquireGPUCommandBuffer failed");

  if (vb_bytes > 0 || ib_bytes > 0 || !pending_tex_uploads_.empty()) {
    if (SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd)) {
      if (vb_bytes > 0) {
        SDL_GPUTransferBufferLocation src{frame_upload_tb_, 0};
        SDL_GPUBufferRegion dst{vertex_buffer_, 0, vb_bytes};
        SDL_UploadToGPUBuffer(cp, &src, &dst, true);
      }
      if (ib_bytes > 0) {
        SDL_GPUTransferBufferLocation src{frame_upload_tb_, kVertexBufferCapacity};
        SDL_GPUBufferRegion dst{index_buffer_, 0, ib_bytes};
        SDL_UploadToGPUBuffer(cp, &src, &dst, true);
      }
      for (const auto& tu : pending_tex_uploads_) {
        SDL_GPUTextureTransferInfo src{tex_upload_tb_, tu.offset, tu.width, tu.height};
        SDL_GPUTextureRegion dst{tu.tex, 0, 0, 0, 0, 0, tu.width, tu.height, 1};
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
      }
      SDL_EndGPUCopyPass(cp);
    }
    for (const auto& tu : pending_tex_uploads_) {
      if (tu.generate_mips && tu.tex) SDL_GenerateMipmapsForGPUTexture(cmd, tu.tex);
    }
  }

  for (size_t i = 0; i < resolved_job_count_; ++i) {
    const auto& job = resolved_surface_jobs_[i];
    auto it = resolved_surfaces_.find(job.phys_base);
    if (it == resolved_surfaces_.end() || !it->second.color_tex || !it->second.depth_tex) continue;
    const ResolvedSurfaceTarget& rt = it->second;
    SDL_GPUColorTargetInfo acti{};
    acti.texture = rt.color_tex;
    acti.load_op = job.has_clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    acti.store_op = SDL_GPU_STOREOP_STORE;
    acti.clear_color = {job.clear_color[0], job.clear_color[1], job.clear_color[2],
                        job.clear_color[3]};
    SDL_GPUDepthStencilTargetInfo adti{};
    adti.texture = rt.depth_tex;
    adti.load_op = SDL_GPU_LOADOP_CLEAR;
    adti.store_op = SDL_GPU_STOREOP_DONT_CARE;
    adti.clear_depth = 1.0f;
    if (SDL_GPURenderPass* arp = SDL_BeginGPURenderPass(cmd, &acti, 1, &adti)) {
      RenderDrawListToPass(cmd, arp, job.draws, rt.width, rt.height);
      SDL_EndGPURenderPass(arp);
    }
  }
  // Keep texture uploads and offscreen resolves alive across dropped frames.
  // Skip only the disposable main pass, FSR and preview download.
  if (!present_main_) {
    idle_slot->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!idle_slot->fence) return fail_frame("Auxiliary submission failed");
    next_slot_ = (next_slot_ + 1u) % kAsyncReadbackSlots;
    log_frame(false);
    FlushPendingTextureReleases();
    return;
  }

  {
    SDL_GPUColorTargetInfo cti{};
    cti.texture = offscreen_color_;
    cti.load_op = SDL_GPU_LOADOP_CLEAR;
    cti.store_op = SDL_GPU_STOREOP_STORE;
    cti.clear_color = {clear_color_[0], clear_color_[1], clear_color_[2], clear_color_[3]};
    SDL_GPUDepthStencilTargetInfo dti{};
    dti.texture = offscreen_depth_;
    dti.load_op = SDL_GPU_LOADOP_CLEAR;
    dti.store_op = SDL_GPU_STOREOP_DONT_CARE;
    dti.clear_depth = 1.0f;

    if (SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cmd, &cti, 1, &dti)) {
      RenderDrawListToPass(cmd, rp, queued_draws_, target_width_, target_height_);
      SDL_EndGPURenderPass(rp);
    }
  }

  // Optional AMD FSR 1.0 EASU + RCAS post-pass inside SDL_GPU.
  Texture* final_tex = offscreen_color_;
  uint32_t final_w = target_width_;
  uint32_t final_h = target_height_;
  const bool use_fsr = (g_tex_upscale_opt.load(std::memory_order_relaxed) == 2) &&
                         (output_width_ > target_width_ || output_height_ > target_height_) &&
                       pipe_fsr_rcas_ != nullptr && fsr_output_color_ != nullptr;
  if (use_fsr) {
    const float sharp = g_fsr_sharp_stops.load(std::memory_order_relaxed);
    Texture* rcas_input = offscreen_color_;
    uint32_t rcas_in_w = target_width_;
    uint32_t rcas_in_h = target_height_;

    if ((output_width_ > target_width_ || output_height_ > target_height_) &&
        pipe_fsr_easu_ != nullptr && fsr_easu_color_ != nullptr) {
      SDL_GPUColorTargetInfo easu_cti{};
      easu_cti.texture = fsr_easu_color_;
      easu_cti.load_op = SDL_GPU_LOADOP_DONT_CARE;
      easu_cti.store_op = SDL_GPU_STOREOP_STORE;
      if (SDL_GPURenderPass* erp = SDL_BeginGPURenderPass(cmd, &easu_cti, 1, nullptr)) {
        SDL_BindGPUGraphicsPipeline(erp, pipe_fsr_easu_);
        SDL_GPUViewport vp{0.0f, 0.0f, float(output_width_), float(output_height_), 0.0f, 1.0f};
        SDL_Rect sc{0, 0, int(output_width_), int(output_height_)};
        SDL_SetGPUViewport(erp, &vp);
        SDL_SetGPUScissor(erp, &sc);
        SDL_GPUTextureSamplerBinding smp_bind{offscreen_color_, point_sampler_};
        SDL_BindGPUFragmentSamplers(erp, 0, &smp_bind, 1);
        FsrConst fc{};
        fc.src_info[0] = float(target_width_);
        fc.src_info[1] = float(target_height_);
        fc.src_info[2] = 1.0f / float(target_width_);
        fc.src_info[3] = 1.0f / float(target_height_);
        fc.dst_info[0] = float(output_width_);
        fc.dst_info[1] = float(output_height_);
        fc.dst_info[2] = sharp;
        SDL_PushGPUFragmentUniformData(cmd, 0, &fc, sizeof(fc));
        SDL_DrawGPUPrimitives(erp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(erp);
      }
      rcas_input = fsr_easu_color_;
      rcas_in_w = output_width_;
      rcas_in_h = output_height_;
    }

    SDL_GPUColorTargetInfo rcas_cti{};
    rcas_cti.texture = fsr_output_color_;
    rcas_cti.load_op = SDL_GPU_LOADOP_DONT_CARE;
    rcas_cti.store_op = SDL_GPU_STOREOP_STORE;
    if (SDL_GPURenderPass* rrp = SDL_BeginGPURenderPass(cmd, &rcas_cti, 1, nullptr)) {
      SDL_BindGPUGraphicsPipeline(rrp, pipe_fsr_rcas_);
      SDL_GPUViewport vp{0.0f, 0.0f, float(output_width_), float(output_height_), 0.0f, 1.0f};
      SDL_Rect sc{0, 0, int(output_width_), int(output_height_)};
      SDL_SetGPUViewport(rrp, &vp);
      SDL_SetGPUScissor(rrp, &sc);
      SDL_GPUTextureSamplerBinding smp_bind{rcas_input, point_sampler_};
      SDL_BindGPUFragmentSamplers(rrp, 0, &smp_bind, 1);
      FsrConst fc{};
      fc.src_info[0] = float(rcas_in_w);
      fc.src_info[1] = float(rcas_in_h);
      fc.src_info[2] = 1.0f / float(rcas_in_w);
      fc.src_info[3] = 1.0f / float(rcas_in_h);
      fc.dst_info[0] = float(output_width_);
      fc.dst_info[1] = float(output_height_);
      fc.dst_info[2] = sharp;
      SDL_PushGPUFragmentUniformData(cmd, 0, &fc, sizeof(fc));
      SDL_DrawGPUPrimitives(rrp, 3, 1, 0, 0);
      SDL_EndGPURenderPass(rrp);
    }
    final_tex = fsr_output_color_;
    final_w = output_width_;
    final_h = output_height_;
  }

  next_slot_ = (next_slot_ + 1u) % kAsyncReadbackSlots;
  if (idle_slot->download_tb &&
      idle_slot->download_tb_bytes >= final_w * final_h * 4u) {
    if (SDL_GPUCopyPass* dcp = SDL_BeginGPUCopyPass(cmd)) {
      SDL_GPUTextureRegion src{final_tex, 0, 0, 0, 0, 0, final_w, final_h, 1};
      SDL_GPUTextureTransferInfo dst{idle_slot->download_tb, 0, final_w, final_h};
      SDL_DownloadFromGPUTexture(dcp, &src, &dst);
      SDL_EndGPUCopyPass(dcp);
    }
    idle_slot->width = final_w;
    idle_slot->height = final_h;
    idle_slot->has_download = true;
    idle_slot->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    if (!idle_slot->fence) idle_slot->has_download = false;
  } else {
    idle_slot->fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  }

  if (!idle_slot->fence) return fail_frame("Native submission failed");
  log_frame(true);
  queued_draws_.clear();
  FlushPendingTextureReleases();

  texture_cpu_ms.store(float(texture_ns) * 1e-6f, std::memory_order_relaxed);
  const float decode_ms = static_cast<float>(static_cast<double>(frame_cpu_ns_) / 1'000'000.0);
  const float submit_ms =
      static_cast<float>(static_cast<double>(NowNs() - submit_begin_ns) / 1'000'000.0);
  smoothed_cpu_ms_ = (smoothed_cpu_ms_ <= 0.0f) ? decode_ms : (smoothed_cpu_ms_ * 0.8f + decode_ms * 0.2f);
  smoothed_gpu_ms_ = (smoothed_gpu_ms_ <= 0.0f) ? submit_ms : (smoothed_gpu_ms_ * 0.8f + submit_ms * 0.2f);

  // A clear-only transition is a valid native frame, not a renderer failure.
  const bool bypass = is_ready() && (frame_pass1_draws_ > 0u || frame_fallback_draws_ == 0u);
  const char* reason = !is_ready() ? "GPU pipelines not ready"
                      : (!bypass ? "native draws failed" : "");
  rex::ui::Presenter::SetBypassXenosPm4(bypass);
  // Native publishes from the same download as the preview. Never let the
  // empty Xenos render target overwrite it, even during controller replays.
  rex::ui::Presenter::SetScreenWatcherPaused(bypass);
  PublishTelemetry(true, true, bypass, reason);
  if (bypass) {
    // VdSwap already signalled this frame. A second ready flag can race
    // the UI thread and present the same guest frame twice.
    rex::ui::Presenter::RecordRenderedFrame();
  }
}

void NativeRenderer::PublishTelemetry(bool active, bool bypass_requested, bool bypass_effective,
                                      const char* fallback_reason) const {
  rex::ui::NativeRendererTelemetry nt{};
  nt.active = active;
  nt.direct_bypass_xenos = bypass_requested;
  nt.device_ready = is_ready();
  nt.bypass_effective = bypass_effective;
  nt.total_draws = frame_pass1_draws_;
  nt.pass1_ui_draws = frame_pass1_draws_;
  nt.fallback_draws = frame_fallback_draws_;
  nt.uploaded_vertex_bytes = static_cast<uint64_t>(staging_vb_.size()) + staging_ib_.size();
  nt.uploaded_constant_bytes = frame_uploaded_const_bytes_;
  nt.native_cpu_ms = smoothed_cpu_ms_;
  nt.native_gpu_ms = smoothed_gpu_ms_;
  nt.native_frame_ms = smoothed_cpu_ms_ + smoothed_gpu_ms_;
  nt.output_width = output_width_;
  nt.output_height = output_height_;
  CopyCString(nt.driver_name, sizeof(nt.driver_name), driver_name_);
  CopyCString(nt.shader_format, sizeof(nt.shader_format), shader_format_name_);
  CopyCString(nt.last_error, sizeof(nt.last_error), last_error_.c_str());
  CopyCString(nt.bypass_fallback_reason, sizeof(nt.bypass_fallback_reason), fallback_reason);
  rex::ui::Presenter::SetNativeRendererTelemetry(nt);
}

bool NativeRenderer::CopyLatestFrameRgba8(uint64_t& in_out_seq, uint32_t& out_w, uint32_t& out_h,
                                          std::vector<uint8_t>& out_rgba8) {
  std::lock_guard<std::mutex> lock(latest_frame_mutex_);
  if (latest_seq_ == 0 || latest_seq_ == in_out_seq || latest_rgba8_.empty()) return false;
  out_w = latest_w_;
  out_h = latest_h_;
  out_rgba8.swap(latest_rgba8_);
  in_out_seq = latest_seq_;
  return true;
}

void NativeRenderer::FlushPendingTextureReleases() {
  if (!device_) {
    pending_release_textures_.clear();
    return;
  }
  for (Texture* tex : pending_release_textures_) {
    if (tex) SDL_ReleaseGPUTexture(device_, tex);
  }
  pending_release_textures_.clear();
}
#endif

void NativeRenderer::ClearTextureCache() {
  for (auto& kv : tex_cache_) {
    if (kv.second.texture) pending_release_textures_.push_back(kv.second.texture);
  }
  tex_cache_.clear();
}

#if !REX_PLATFORM_IOS
void NativeRenderer::ReleaseResolvedSurfaces() {
  if (!device_) return;
  for (auto& kv : resolved_surfaces_) {
    if (kv.second.color_tex) SDL_ReleaseGPUTexture(device_, kv.second.color_tex);
    if (kv.second.depth_tex) SDL_ReleaseGPUTexture(device_, kv.second.depth_tex);
  }
  resolved_surfaces_.clear();
  resolved_surface_jobs_.clear();
}

void NativeRenderer::ReleaseRenderTargetResources() {
  if (!device_) return;
  for (auto& slot : async_slots_) {
    DrainCompletedSlot(slot, true);
    if (slot.download_tb) { SDL_ReleaseGPUTransferBuffer(device_, slot.download_tb); slot.download_tb = nullptr; }
    slot.download_tb_bytes = 0;
  }
  if (offscreen_color_) { SDL_ReleaseGPUTexture(device_, offscreen_color_); offscreen_color_ = nullptr; }
  if (offscreen_depth_) { SDL_ReleaseGPUTexture(device_, offscreen_depth_); offscreen_depth_ = nullptr; }
  if (fsr_easu_color_) { SDL_ReleaseGPUTexture(device_, fsr_easu_color_); fsr_easu_color_ = nullptr; }
  if (fsr_output_color_) { SDL_ReleaseGPUTexture(device_, fsr_output_color_); fsr_output_color_ = nullptr; }
  ReleaseResolvedSurfaces();
}

void NativeRenderer::ReleaseGpuResources() {
  if (!device_) return;
  ReleaseRenderTargetResources();
  ClearTextureCache();
  FlushPendingTextureReleases();
  if (bink_tex_) { SDL_ReleaseGPUTexture(device_, bink_tex_); bink_tex_ = nullptr; }
  if (white_texture_) { SDL_ReleaseGPUTexture(device_, white_texture_); white_texture_ = nullptr; }
  if (fallback_checker_tex_) { SDL_ReleaseGPUTexture(device_, fallback_checker_tex_); fallback_checker_tex_ = nullptr; }
  if (vertex_buffer_) { SDL_ReleaseGPUBuffer(device_, vertex_buffer_); vertex_buffer_ = nullptr; }
  if (index_buffer_) { SDL_ReleaseGPUBuffer(device_, index_buffer_); index_buffer_ = nullptr; }
  if (frame_upload_tb_) { SDL_ReleaseGPUTransferBuffer(device_, frame_upload_tb_); frame_upload_tb_ = nullptr; }
  if (tex_upload_tb_) { SDL_ReleaseGPUTransferBuffer(device_, tex_upload_tb_); tex_upload_tb_ = nullptr; tex_upload_tb_bytes_ = 0; }
  if (linear_sampler_) { SDL_ReleaseGPUSampler(device_, linear_sampler_); linear_sampler_ = nullptr; }
  if (linear_wrap_sampler_) { SDL_ReleaseGPUSampler(device_, linear_wrap_sampler_); linear_wrap_sampler_ = nullptr; }
  if (point_sampler_) { SDL_ReleaseGPUSampler(device_, point_sampler_); point_sampler_ = nullptr; }
  if (point_wrap_sampler_) { SDL_ReleaseGPUSampler(device_, point_wrap_sampler_); point_wrap_sampler_ = nullptr; }
  for (auto& p : pipe_pass1_ui_) {
    if (p) { SDL_ReleaseGPUGraphicsPipeline(device_, p); p = nullptr; }
  }
  for (auto& kv : guest_ui_pipelines_) {
    if (kv.second) SDL_ReleaseGPUGraphicsPipeline(device_, kv.second);
  }
  guest_ui_pipelines_.clear();
  if (pipe_fsr_easu_) { SDL_ReleaseGPUGraphicsPipeline(device_, pipe_fsr_easu_); pipe_fsr_easu_ = nullptr; }
  if (pipe_fsr_rcas_) { SDL_ReleaseGPUGraphicsPipeline(device_, pipe_fsr_rcas_); pipe_fsr_rcas_ = nullptr; }
  if (ui_vs_) { SDL_ReleaseGPUShader(device_, ui_vs_); ui_vs_ = nullptr; }
  if (ui_fs_) { SDL_ReleaseGPUShader(device_, ui_fs_); ui_fs_ = nullptr; }
  if (fsr_vs_) { SDL_ReleaseGPUShader(device_, fsr_vs_); fsr_vs_ = nullptr; }
  if (fsr_easu_ps_) { SDL_ReleaseGPUShader(device_, fsr_easu_ps_); fsr_easu_ps_ = nullptr; }
  if (fsr_rcas_ps_) { SDL_ReleaseGPUShader(device_, fsr_rcas_ps_); fsr_rcas_ps_ = nullptr; }
  SDL_DestroyGPUDevice(device_);
  device_ = nullptr;
}

void NativeRenderer::Shutdown() {
  ReleaseGpuResources();
  init_failed_ = false;
  frame_open_ = false;
  PublishTelemetry(false, false, false, "");
  rex::ui::Presenter::SetBypassXenosPm4(false);
}
#endif

}  // namespace detail
#if REX_PLATFORM_IOS
void ExpandHdAtlas(const uint8_t* data, uint32_t width, uint32_t height, std::vector<uint8_t>& rgba) {
  detail::DecodeTightBc3Rgba8(data, width, height, rgba);
}
#endif
}  // namespace peggle2::native_renderer
