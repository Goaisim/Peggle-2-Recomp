#include "generated/default/peggle2_pch.h"
#include "native_renderer.h"
#include "native_renderer_internal.h"

#if !REX_PLATFORM_IOS

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#include <cstdlib>
#endif

#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/presenter.h>

#if defined(__APPLE__)
#define PEGGLE_HOST_FUNC(name) __imp__##name
#else
#define PEGGLE_HOST_FUNC(name) __imp__##name
#endif

// ReXGlue generated guest symbols overridden cleanly here without editing generated/default/.
extern "C" {
REX_FUNC(__imp__sub_8261AAA8);  // SetViewport
REX_FUNC(__imp__sub_8261AE40);  // SetRenderTarget
REX_FUNC(__imp__sub_8261B1D0);  // SetDepthStencilSurface
REX_FUNC(__imp__sub_8261D0A0);  // SetTexture
REX_FUNC(__imp__sub_8261A500);  // SetStreamSource
REX_FUNC(__imp__sub_8261A6A8);  // SetIndices
REX_FUNC(__imp__sub_82613570);  // SetFVF
REX_FUNC(__imp__sub_82611B58);  // SetVertexDeclaration
REX_FUNC(__imp__sub_8261EE00);  // Clear
REX_FUNC(__imp__sub_8261F310);  // Swap Resolve
REX_FUNC(__imp__sub_82622140);  // Device Resolve
REX_FUNC(__imp__sub_826221A0);  // BeginVertices
REX_FUNC(__imp__sub_82622190);  // EndVertices
REX_FUNC(__imp__sub_82622660);  // DrawVerticesUP
REX_FUNC(__imp__sub_826226A8);  // DrawIndexedVertices
}

namespace peggle2::native_renderer {

using detail::GuestTextureDebugInfo;
using detail::NativeRenderer;
using detail::Pass1PSConst;
using detail::Pass1VSConst;
using detail::UIBlendMode;
using detail::UIVertex;

namespace {

constexpr uint32_t kMaxVerticesPerDraw = 65536u;
constexpr uint32_t kMaxIndicesPerDraw = 196608u;
constexpr float kMinUIExtent = 1.0f / 1280.0f;

constexpr uint8_t kUsagePosition = 0;
constexpr uint8_t kUsageColor = 10;
constexpr uint8_t kUsagePositionT = 9;
constexpr uint8_t kUsageTexCoord = 5;

inline bool IsNativeDiagEnabled() noexcept {
  static const bool s_diag = []() noexcept {
#ifdef _WIN32
    char* buf = nullptr;
    size_t sz = 0;
    const bool set = (_dupenv_s(&buf, &sz, "PEGGLE_NATIVE_DIAG") == 0 && buf && buf[0] == '1');
    if (buf) std::free(buf);
    return set;
#else
    const char* v = std::getenv("PEGGLE_NATIVE_DIAG");
    return v && v[0] == '1';
#endif
  }();
  return s_diag;
}

inline uint32_t GetNativeDiagFrame() noexcept {
  static const uint32_t s_frame = []() noexcept -> uint32_t {
#ifdef _WIN32
    char* buf = nullptr;
    size_t sz = 0;
    uint32_t val = 0;
    if (_dupenv_s(&buf, &sz, "PEGGLE_NATIVE_DIAG_FRAME") == 0 && buf && buf[0]) {
      val = static_cast<uint32_t>(std::strtoul(buf, nullptr, 10));
    }
    if (buf) std::free(buf);
    return val;
#else
    const char* v = std::getenv("PEGGLE_NATIVE_DIAG_FRAME");
    return (v && v[0]) ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0u;
#endif
  }();
  return s_frame;
}

std::atomic<bool> g_native_diag_oneshot_req{false};
std::atomic<bool> g_native_diag_oneshot_active{false};

inline uint16_t Swap16(uint16_t v) noexcept {
  return static_cast<uint16_t>((v << 8) | (v >> 8));
}

inline uint32_t CanonicalGpuBase(uint32_t f1_word) noexcept {
  const uint32_t addr = f1_word & 0xFFFFF000u;
  if (addr == 0u) return 0u;
  const uint32_t phys_bias = (addr >= 0xE0000000u) ? 0x1000u : 0u;
  return ((addr & 0x1FFFFFFFu) + phys_bias) & 0x1FFFFFFFu;
}

inline uint32_t Swap32(uint32_t v) noexcept {
  return (v << 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u) | (v >> 24);
}

inline uint16_t ReadBeU16(const uint8_t* p) noexcept {
  uint16_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return Swap16(v);
}

inline uint32_t ReadBeU32(const uint8_t* p) noexcept {
  uint32_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return Swap32(v);
}

inline float ReadBeF32(const uint8_t* p) noexcept {
  return std::bit_cast<float>(ReadBeU32(p));
}

inline float HalfToFloat(uint16_t h) noexcept {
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

inline const uint8_t* GuestBytes(const uint8_t* base, uint32_t guest_addr) noexcept {
  if (!base || guest_addr < 0x10000u || guest_addr >= 0xFFFFFF00u) return nullptr;
  const uint32_t phys_bias = (guest_addr >= 0xE0000000u) ? 0x1000u : 0u;
  return base + guest_addr + phys_bias;
}

inline const uint8_t* GuestGpuPhysicalBytes(const uint8_t* base, uint32_t gpu_addr) noexcept {
  if (!base || gpu_addr == 0u) return nullptr;
  const uint32_t phys_bias = (gpu_addr >= 0xE0000000u) ? 0x1000u : 0u;
  const uint32_t phys = ((gpu_addr & 0x1FFFFFFFu) + phys_bias) & 0x1FFFFFFFu;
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

void DecodeElementFloat4(const uint8_t* ptr, uint32_t type, uint8_t usage, float out[4]) noexcept {
  out[0] = out[1] = out[2] = 0.0f;
  out[3] = 1.0f;
  const uint32_t fmt = type & 0x3Fu;
  const bool is_signed = (type & 0x100u) != 0u;
  const bool is_int = (type & 0x200u) != 0u;
  const bool is_d3dcolor =
      (type == 0x00182886u) ||
      (fmt == 0x06u && (((type & 0x800u) != 0u) || usage == kUsageColor) && !is_signed && !is_int);
  switch (fmt) {
    case 0x24:
    case 0x21:
      out[0] = ReadBeF32(ptr);
      break;
    case 0x25:
    case 0x22:
      out[0] = ReadBeF32(ptr);
      out[1] = ReadBeF32(ptr + 4);
      break;
    case 0x39:
      out[0] = ReadBeF32(ptr);
      out[1] = ReadBeF32(ptr + 4);
      out[2] = ReadBeF32(ptr + 8);
      break;
    case 0x26:
    case 0x23:
    case 0x27:
      out[0] = ReadBeF32(ptr);
      out[1] = ReadBeF32(ptr + 4);
      out[2] = ReadBeF32(ptr + 8);
      out[3] = ReadBeF32(ptr + 12);
      break;
    case 0x06: {
      const uint32_t v = ReadBeU32(ptr);
      if (is_d3dcolor) {
        out[0] = static_cast<float>((v >> 16) & 0xFFu) / 255.0f;
        out[1] = static_cast<float>((v >> 8) & 0xFFu) / 255.0f;
        out[2] = static_cast<float>(v & 0xFFu) / 255.0f;
        out[3] = static_cast<float>((v >> 24) & 0xFFu) / 255.0f;
      } else {
        const uint32_t endian = (type >> 6) & 0x3u;
        uint8_t b[4]{ptr[0], ptr[1], ptr[2], ptr[3]};
        if (endian == 2u) {
          b[0] = static_cast<uint8_t>(v & 0xFFu);
          b[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
          b[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
          b[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
        } else if (endian == 1u) {
          b[0] = ptr[1]; b[1] = ptr[0]; b[2] = ptr[3]; b[3] = ptr[2];
        }
        for (int c = 0; c < 4; ++c) {
          if (is_signed) {
            const float s = static_cast<float>(static_cast<int8_t>(b[c]));
            out[c] = is_int ? s : std::clamp(s / 127.0f, -1.0f, 1.0f);
          } else {
            const float u = static_cast<float>(b[c]);
            out[c] = is_int ? u : (u / 255.0f);
          }
        }
      }
      break;
    }
    case 0x19:
      for (int c = 0; c < 2; ++c) {
        const uint16_t raw = ReadBeU16(ptr + c * 2);
        if (is_signed) {
          const float s = static_cast<float>(static_cast<int16_t>(raw));
          out[c] = is_int ? s : std::clamp(s / 32767.0f, -1.0f, 1.0f);
        } else {
          const float u = static_cast<float>(raw);
          out[c] = is_int ? u : (u / 65535.0f);
        }
      }
      break;
    case 0x1A:
      for (int c = 0; c < 4; ++c) {
        const uint16_t raw = ReadBeU16(ptr + c * 2);
        if (is_signed) {
          const float s = static_cast<float>(static_cast<int16_t>(raw));
          out[c] = is_int ? s : std::clamp(s / 32767.0f, -1.0f, 1.0f);
        } else {
          const float u = static_cast<float>(raw);
          out[c] = is_int ? u : (u / 65535.0f);
        }
      }
      break;
    case 0x1F:
      out[0] = HalfToFloat(ReadBeU16(ptr));
      out[1] = HalfToFloat(ReadBeU16(ptr + 2));
      break;
    case 0x20:
      out[0] = HalfToFloat(ReadBeU16(ptr));
      out[1] = HalfToFloat(ReadBeU16(ptr + 2));
      out[2] = HalfToFloat(ReadBeU16(ptr + 4));
      out[3] = HalfToFloat(ReadBeU16(ptr + 6));
      break;
    case 0x07: {
      const uint32_t v = ReadBeU32(ptr);
      auto dec10 = [is_signed](uint32_t bits) -> float {
        if (is_signed) {
          int32_t s = static_cast<int32_t>(bits << 22) >> 22;
          return std::clamp(static_cast<float>(s) / 511.0f, -1.0f, 1.0f);
        }
        return static_cast<float>(bits & 0x3FFu) / 1023.0f;
      };
      out[0] = dec10(v & 0x3FFu);
      out[1] = dec10((v >> 10) & 0x3FFu);
      out[2] = dec10((v >> 20) & 0x3FFu);
      out[3] = 1.0f;
      break;
    }
    default:
      out[0] = ReadBeF32(ptr);
      out[1] = ReadBeF32(ptr + 4);
      out[2] = ReadBeF32(ptr + 8);
      break;
  }
}

bool IsFiniteMat4x4(const float* m) noexcept {
  for (int i = 0; i < 16; ++i) {
    if (!std::isfinite(m[i]) || std::fabs(m[i]) > 1e6f) return false;
  }
  return true;
}

bool ValidateAndPrepare2DMatrix(const float raw[16], const std::vector<UIVertex>& verts,
                                float vp_w, float vp_h, float out_m[16]) noexcept {
  auto try_mat = [&](const float m[16]) -> bool {
    if (!IsFiniteMat4x4(m) || verts.empty()) return false;
    // Free Ball batches offscreen particles with the visible bucket front.
    // A known pixel-to-clip projection is valid even when the first sprites
    // are far outside the viewport. Let the GPU clip those triangles.
    const bool pixel_projection =
        std::fabs(m[0] * vp_w - 2.f) < 1e-4f && std::fabs(m[5] * vp_h + 2.f) < 1e-4f &&
        std::fabs(m[3] + 1.f) < 1e-4f && std::fabs(m[7] - 1.f) < 1e-4f &&
        m[1] == 0.f && m[2] == 0.f && m[4] == 0.f && m[6] == 0.f &&
        m[12] == 0.f && m[13] == 0.f && m[14] == 0.f && m[15] == 1.f;
    const size_t n = std::min<size_t>(verts.size(), 16u);
    float in_min_x = 1e9f, in_max_x = -1e9f, in_min_y = 1e9f, in_max_y = -1e9f;
    float min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
    for (size_t i = 0; i < n; ++i) {
      const float* p = verts[i].pos;
      if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return false;
      in_min_x = std::min(in_min_x, p[0]); in_max_x = std::max(in_max_x, p[0]);
      in_min_y = std::min(in_min_y, p[1]); in_max_y = std::max(in_max_y, p[1]);
      const float cx = p[0] * m[0] + p[1] * m[1] + p[2] * m[2] + m[3];
      const float cy = p[0] * m[4] + p[1] * m[5] + p[2] * m[6] + m[7];
      const float cw = p[0] * m[12] + p[1] * m[13] + p[2] * m[14] + m[15];
      if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw) ||
          cw <= 0.25f || cw >= 4.0f) {
        return false;
      }
      const float nx = cx / cw, ny = cy / cw;
      if (!pixel_projection && (std::fabs(nx) > 2.5f || std::fabs(ny) > 2.5f)) return false;
      min_x = std::min(min_x, nx); max_x = std::max(max_x, nx);
      min_y = std::min(min_y, ny); max_y = std::max(max_y, ny);
    }
    const bool in_has_area = (in_max_x - in_min_x) > 1e-4f && (in_max_y - in_min_y) > 1e-4f;
    if (in_has_area && ((max_x - min_x) <= kMinUIExtent || (max_y - min_y) <= kMinUIExtent)) {
      return false;
    }
    return (max_x - min_x) > 1e-4f || (max_y - min_y) > 1e-4f || std::fabs(max_x) <= 2.0f;
  };

  float tr[16]{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) tr[r * 4 + c] = raw[c * 4 + r];
  }
  const bool raw_affine =
      std::fabs(raw[12]) + std::fabs(raw[13]) + std::fabs(raw[14]) < 1e-3f &&
      std::fabs(raw[15] - 1.0f) < 0.05f;
  const bool tr_affine =
      std::fabs(raw[3]) + std::fabs(raw[7]) + std::fabs(raw[11]) < 1e-3f &&
      std::fabs(raw[15] - 1.0f) < 0.05f;

  auto accept = [&](const float m[16]) -> bool {
    std::memcpy(out_m, m, 16u * sizeof(float));
    out_m[8] = 0.0f;
    out_m[9] = 0.0f;
    out_m[10] = 0.0f;
    out_m[11] = 0.5f;
    return true;
  };
  if (tr_affine && !raw_affine) {
    if (try_mat(tr)) return accept(tr);
    if (try_mat(raw)) return accept(raw);
  } else {
    if (try_mat(raw)) return accept(raw);
    if (try_mat(tr)) return accept(tr);
  }
  return false;
}

bool ValidateAndPrepare2DMatrix3x4(const float raw[12], const std::vector<UIVertex>& verts,
                                   float vp_w, float vp_h, float out_m[16]) noexcept {
  for (int i = 0; i < 12; ++i) {
    if (!std::isfinite(raw[i]) || std::fabs(raw[i]) > 1e5f) return false;
  }
  if (verts.empty() || vp_w <= 1.0f || vp_h <= 1.0f) return false;
  const float sx = 2.0f / vp_w, sy = -2.0f / vp_h;
  const float m_px[16]{
      raw[0] * sx,  raw[1] * sx,  raw[2] * sx,  raw[3] * sx - 1.0f,
      raw[4] * sy,  raw[5] * sy,  raw[6] * sy,  raw[7] * sy + 1.0f,
      0.0f,         0.0f,         0.0f,         0.5f,
      raw[8],       raw[9],       raw[10],      raw[11],
  };
  const float m_ndc[16]{
      raw[0], raw[1], raw[2], raw[3],
      raw[4], raw[5], raw[6], raw[7],
      0.0f,   0.0f,   0.0f,   0.5f,
      raw[8], raw[9], raw[10], raw[11],
  };
  if (std::fabs(raw[8]) + std::fabs(raw[9]) + std::fabs(raw[10]) < 1e-3f &&
      std::fabs(raw[11] - 1.0f) < 0.05f) {
    if (ValidateAndPrepare2DMatrix(m_px, verts, vp_w, vp_h, out_m)) return true;
    if (ValidateAndPrepare2DMatrix(m_ndc, verts, vp_w, vp_h, out_m)) return true;
  }
  return false;
}

bool ValidateAndSelect2DPerspMatrix(const std::array<float, 256 * 4>& vs_consts,
                                    const std::vector<UIVertex>& verts, float out_m[16]) noexcept {
  if (verts.empty()) return false;
  const size_t n = std::min<size_t>(verts.size(), 16u);
  auto score = [&](const float m[16], int& out_score) -> bool {
    if (!IsFiniteMat4x4(m)) return false;
    const float pm = std::fabs(m[12]) + std::fabs(m[13]) + std::fabs(m[14]);
    if (pm <= 0.02f || pm > 50.0f) return false;
    size_t valid = 0;
    for (size_t i = 0; i < n; ++i) {
      const float* p = verts[i].pos;
      const float cx = p[0] * m[0] + p[1] * m[1] + p[2] * m[2] + m[3];
      const float cy = p[0] * m[4] + p[1] * m[5] + p[2] * m[6] + m[7];
      const float cw = p[0] * m[12] + p[1] * m[13] + p[2] * m[14] + m[15];
      if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw)) return false;
      if (cw <= 0.05f) continue;
      if (std::fabs(cx / cw) <= 4.0f && std::fabs(cy / cw) <= 4.0f) ++valid;
    }
    if (valid == 0 || valid * 2u < n) return false;
    out_score = static_cast<int>(valid * 10u);
    return true;
  };
  int best = -1;
  bool found = false;
  for (uint32_t reg : {0u, 4u, 8u, 12u}) {
    const float* raw = &vs_consts[reg * 4u];
    const float tr[16]{
        raw[0], raw[4], raw[8],  raw[12],
        raw[1], raw[5], raw[9],  raw[13],
        raw[2], raw[6], raw[10], raw[14],
        raw[3], raw[7], raw[11], raw[15],
    };
    int s = 0;
    if (score(raw, s) && s > best) { best = s; std::memcpy(out_m, raw, 64); found = true; }
    if (score(tr, s) && s > best)  { best = s; std::memcpy(out_m, tr,  64); found = true; }
  }
  if (found) {
    out_m[8] = out_m[9] = out_m[10] = 0.0f;
    out_m[11] = 0.5f;
  }
  return found;
}

struct ParsedVertexElem {
  uint16_t stream = 0;
  uint16_t offset = 0;
  uint32_t type = 0;
  uint8_t usage = 0;
  uint8_t usage_index = 0;
};

struct StreamBinding {
  uint32_t gpu_addr = 0;
  uint32_t stride = 0;
};

struct PendingBeginVertices {
  bool active = false;
  uint32_t dev_addr = 0;
  uint32_t prim_type = 0;
  uint32_t vertex_count = 0;
  uint32_t stride = 0;
  uint32_t alloc_addr = 0;
};

thread_local int t_resolve_depth = 0;
thread_local int t_draw_up_depth = 0;
thread_local PendingBeginVertices t_pending_begin{};

struct ScopedResolveGuard {
  ScopedResolveGuard() noexcept { ++t_resolve_depth; }
  ~ScopedResolveGuard() noexcept { --t_resolve_depth; }
};

struct ScopedDrawUpGuard {
  ScopedDrawUpGuard() noexcept { ++t_draw_up_depth; }
  ~ScopedDrawUpGuard() noexcept { --t_draw_up_depth; }
};

class NativeD3D9StateTracker {
 public:
  static NativeD3D9StateTracker& Instance() {
    static NativeD3D9StateTracker inst;
    return inst;
  }

  void OnSetViewport(float x, float y, float w, float h, float min_z, float max_z) {
    if (!std::isfinite(w) || !std::isfinite(h) || w <= 0.0f || h <= 0.0f || w > 4096.0f ||
        h > 4096.0f) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    viewport_[0] = std::isfinite(x) ? x : 0.0f;
    viewport_[1] = std::isfinite(y) ? y : 0.0f;
    viewport_[2] = w;
    viewport_[3] = h;
    viewport_[4] = std::isfinite(min_z) ? min_z : 0.0f;
    viewport_[5] = std::isfinite(max_z) ? max_z : 1.0f;
    renderer_.SetViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3], viewport_[4],
                          viewport_[5]);
  }

  void OnSetRenderTarget(uint32_t index, uint32_t surf_addr) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index == 0u) {
      rt0_ = surf_addr;
      const uint32_t tf = GetNativeDiagFrame();
      if (IsNativeDiagEnabled() &&
          (frame_counter_ == 2200u || (frame_counter_ >= 2398u && frame_counter_ <= 2402u) ||
           (tf != 0u && (frame_counter_ == tf || frame_counter_ == tf + 1u)) ||
           (surf_addr != 0u && main_rt0_ != 0u && surf_addr != main_rt0_ && diag_aux_logs_ < 120u))) {
        ++diag_aux_logs_;
        REXLOG_INFO("[NativeDiag][RT] f={} surf=0x{:08X} main=0x{:08X} vp=({:.0f}x{:.0f})",
                    frame_counter_, surf_addr, main_rt0_, viewport_[2], viewport_[3]);
      }
    }
  }

  void OnSetStreamSource(const uint8_t* base, uint32_t stream, uint32_t vb_addr, uint32_t offset,
                         uint32_t stride) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stream >= streams_.size()) return;
    if (vb_addr == 0u) {
      streams_[stream] = StreamBinding{};
      return;
    }
    if (const uint8_t* vb = GuestBytes(base, vb_addr)) {
      const uint32_t gpu_base = ReadBeU32(vb + 24u);
      streams_[stream] = StreamBinding{gpu_base + offset, stride};
    }
  }

  void OnSetIndices(uint32_t ib_addr) {
    std::lock_guard<std::mutex> lock(mutex_);
    ib_addr_ = ib_addr;
  }

  void OnSetTexture(uint32_t sampler, uint32_t tex_addr) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (sampler < textures_.size()) textures_[sampler] = tex_addr;
  }

  void OnSetVertexDeclaration(uint32_t vdecl_addr) {
    std::lock_guard<std::mutex> lock(mutex_);
    vdecl_addr_ = vdecl_addr;
  }

  void OnClear(uint32_t dev_addr, uint32_t flags, uint32_t argb_color) {
    if (!IsNativeRendererActive()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    (void)dev_addr;
    const uint32_t tf = GetNativeDiagFrame();
    if (IsNativeDiagEnabled() &&
        ((frame_counter_ >= 2398u && frame_counter_ <= 2402u) ||
         (tf != 0u && (frame_counter_ == tf || frame_counter_ == tf + 1u)) ||
         (rt0_ != 0u && main_rt0_ != 0u && rt0_ != main_rt0_ && diag_aux_logs_ < 160u))) {
      REXLOG_INFO("[NativeDiag][Clear] f={} rt0=0x{:08X} main=0x{:08X} flags=0x{:X} argb=0x{:08X} vp=({:.0f}x{:.0f})",
                  frame_counter_, rt0_, main_rt0_, flags, argb_color, viewport_[2], viewport_[3]);
    }
    if ((flags & 1u) != 0u) {
      const float a = static_cast<float>((argb_color >> 24) & 0xFFu) / 255.0f;
      const float r = static_cast<float>((argb_color >> 16) & 0xFFu) / 255.0f;
      const float g = static_cast<float>((argb_color >> 8) & 0xFFu) / 255.0f;
      const float b = static_cast<float>(argb_color & 0xFFu) / 255.0f;
      if (rt0_ != 0u && main_rt0_ != 0u && rt0_ != main_rt0_) {
        EnsureFrameStarted();
        if (frame_begun_) renderer_.ClearAuxUISurface(rt0_, r, g, b, a);
      } else if (rt0_ == 0u || rt0_ == main_rt0_ ||
                 (viewport_[2] >= 1200.0f && viewport_[3] >= 680.0f)) {
        pending_clear_[0] = r; pending_clear_[1] = g;
        pending_clear_[2] = b; pending_clear_[3] = a;
        if (!frame_begun_ && renderer_.is_ready()) {
          renderer_.BeginFrame(r, g, b, a);
          renderer_.SetViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3],
                                viewport_[4], viewport_[5]);
          frame_begun_ = true;
        } else if (frame_begun_) {
          renderer_.SetClearColor(r, g, b, a);
        }
      }
    }
  }

  void OnResolve(const uint8_t* base, uint32_t dest_tex_addr, bool is_swap_resolve = false,
                 const char* phase = "pre") {
    if (!IsNativeRendererActive()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!dest_tex_addr) return;
    if (is_swap_resolve && rt0_ != 0u) {
      main_rt0_ = rt0_;
      return;
    }
    if (const uint8_t* tex = GuestBytes(base, dest_tex_addr)) {
      const uint32_t f1 = ReadBeU32(tex + 32u);
      const uint32_t f2 = ReadBeU32(tex + 36u);
      const uint32_t rw = (f2 & 0x1FFFu) + 1u;
      const uint32_t rh = ((f2 >> 13) & 0x1FFFu) + 1u;
      const uint32_t rfmt = f1 & 0x3Fu;
      const uint32_t raw_base = f1 & 0xFFFFF000u;
      const uint32_t base_addr = CanonicalGpuBase(f1);
      const bool is_swap_tex =
          (dest_tex_addr == 0x40E2CF50u || dest_tex_addr == 0x40E2D020u ||
           raw_base == 0xFE865000u || raw_base == 0xFE4CD000u);
      if (IsNativeDiagEnabled() && !is_swap_resolve && !is_swap_tex && diag_res_logs_ < 200u) {
        ++diag_res_logs_;
        REXLOG_INFO("[NativeDiag][Resolve:{}] f={} dest=0x{:08X} base=0x{:08X} (raw=0x{:08X}) {}x{} fmt={} rt0=0x{:08X} main=0x{:08X}",
                    phase, frame_counter_, dest_tex_addr, base_addr, raw_base, rw, rh, rfmt, rt0_, main_rt0_);
      }
      if (base_addr != 0u && !is_swap_tex) {
        RecordResolvedRtBase(base_addr);
        if (main_rt0_ != 0u && rt0_ != 0u && rt0_ != main_rt0_) {
          renderer_.CaptureUISurface(rt0_, base_addr, rw, rh);
        }
      }
    }
  }

  void OnDrawVerticesUP(const uint8_t* base, uint32_t dev_addr, uint32_t prim_type,
                        uint32_t vertex_count, uint32_t vertex_data_addr, uint32_t stride_bytes) {
    if (!IsNativeRendererActive()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const uint8_t* up_ptr = GuestBytes(base, vertex_data_addr);
    if (!up_ptr || !stride_bytes) {
      if (IsNativeDiagEnabled() && frame_counter_ < 3u) {
        REXLOG_INFO("[NativeDiag][SkipUP] f={} addr=0x{:08X} stride={}", frame_counter_,
                    vertex_data_addr, stride_bytes);
      }
      return;
    }
    DispatchDraw(base, dev_addr, prim_type, false, vertex_count, 0u, 0, nullptr, 0u, false,
                 up_ptr, stride_bytes);
  }

  void OnDrawIndexedVertices(const uint8_t* base, uint32_t dev_addr, uint32_t prim_type,
                             int32_t base_vertex_index, uint32_t start_index,
                             uint32_t index_count) {
    if (!IsNativeRendererActive()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const uint8_t* dev = GuestBytes(base, dev_addr);
    const uint32_t active_ib = ib_addr_ ? ib_addr_ : (dev ? ReadBeU32(dev + 12812u) : 0u);
    const uint8_t* ib_obj = GuestBytes(base, active_ib);
    if (!ib_obj || index_count == 0u || index_count > kMaxIndicesPerDraw) {
      if (IsNativeDiagEnabled() && diag_skip_logs_ < 16u) {
        ++diag_skip_logs_;
        REXLOG_INFO("[NativeDiag][SkipIB] f={} active_ib=0x{:08X} cnt={}", frame_counter_,
                    active_ib, index_count);
      }
      return;
    }

    const bool is_32bit = (ReadBeU32(ib_obj + 0u) & 0x80000000u) != 0u;
    const uint32_t ib_data_addr = ReadBeU32(ib_obj + 24u);
    const uint8_t* ib_data =
        GuestGpuPhysicalBytes(base, ib_data_addr + start_index * (is_32bit ? 4u : 2u));
    if (!ib_data) return;

    const uint32_t sentinel = is_32bit ? 0xFFFFFFFFu : 0xFFFFu;
    uint32_t min_idx = sentinel, max_idx = 0;
    for (uint32_t i = 0; i < index_count; ++i) {
      const uint32_t idx = is_32bit ? ReadBeU32(ib_data + i * 4u) : ReadBeU16(ib_data + i * 2u);
      if (idx == sentinel) continue;
      min_idx = std::min(min_idx, idx);
      max_idx = std::max(max_idx, idx);
    }
    if (min_idx > max_idx) return;

    const int64_t rel_start = std::max<int64_t>(0, int64_t(min_idx) + base_vertex_index);
    const int64_t span = int64_t(max_idx) + base_vertex_index - rel_start + 1;
    const uint32_t vcount = (span > 0 && span <= kMaxVerticesPerDraw) ? uint32_t(span) : 0u;
    DispatchDraw(base, dev_addr, prim_type, true, vcount, uint32_t(rel_start), base_vertex_index,
                 ib_data, index_count, is_32bit, nullptr, 0u);
  }

  void OnSwap(const uint8_t* base) {
    const bool want = IsNativeRendererActive();
    if (!want) {
      if (was_active_.exchange(false, std::memory_order_acq_rel)) {
        std::lock_guard<std::mutex> lock(mutex_);
        frame_begun_ = false;
        rex::ui::Presenter::SetBypassXenosPm4(false);
        renderer_.PublishTelemetry(false, false, false, "");
      }
      return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    was_active_.store(true, std::memory_order_release);
    if (!renderer_.is_ready()) {
      if (!renderer_.Initialize(false)) {
        rex::ui::Presenter::SetBypassXenosPm4(false);
        renderer_.PublishTelemetry(true, true, false, "SDL_GPU init failed");
        return;
      }
    }
    if (!frame_begun_) {
      renderer_.BeginFrame(pending_clear_[0], pending_clear_[1], pending_clear_[2],
                           pending_clear_[3]);
      renderer_.SetViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3],
                            viewport_[4], viewport_[5]);
      frame_begun_ = true;
    }
    if (IsNativeDiagEnabled() &&
        (frame_counter_ < 3u || frame_counter_ == 300u || frame_counter_ == 1200u)) {
      REXLOG_INFO("[NativeDiag][Swap] f={} rt0=0x{:08X} main=0x{:08X} draws={}",
                  frame_counter_, rt0_, main_rt0_, renderer_.Draws2D());
    }
    renderer_.EndFrameAndPresent();
    frame_begun_ = false;
    frame_wrote_alpha_mask_ = false;
    ++frame_counter_;
    if (IsNativeDiagEnabled()) {
      g_native_diag_oneshot_active.store(
          g_native_diag_oneshot_req.exchange(false, std::memory_order_acq_rel),
          std::memory_order_release);
    }
  }

  void NotifyToggle() {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool want = IsNativeRendererActive();
    if (!want) {
      was_active_.store(false, std::memory_order_release);
      frame_begun_ = false;
      rex::ui::Presenter::SetBypassXenosPm4(false);
      renderer_.PublishTelemetry(false, false, false, "");
      return;
    }
    was_active_.store(true, std::memory_order_release);
    if (!renderer_.Initialize(false)) {
      rex::ui::Presenter::SetBypassXenosPm4(false);
      renderer_.PublishTelemetry(true, true, false, "SDL_GPU init failed");
    }
  }

  void Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    was_active_.store(false, std::memory_order_release);
    frame_begun_ = false;
    renderer_.Shutdown();
  }

 private:
  NativeD3D9StateTracker() : renderer_(detail::GetGlobalRenderer()) {}

  void RecordResolvedRtBase(uint32_t base_addr) noexcept {
    for (const auto& e : resolved_rt_bases_) {
      if (e.base == base_addr) return;
    }
    resolved_rt_bases_[resolved_rt_head_ % resolved_rt_bases_.size()].base = base_addr;
    ++resolved_rt_head_;
  }

  bool IsResolvedRtBase(uint32_t base_addr) const noexcept {
    if (!base_addr) return false;
    for (const auto& e : resolved_rt_bases_) {
      if (e.base == base_addr) return true;
    }
    return false;
  }

  bool GetParsedVertexDecl(const uint8_t* base, uint32_t vdecl_addr,
                           const std::vector<ParsedVertexElem>*& out_elems,
                           bool& out_is_pretransformed) {
    out_elems = nullptr;
    out_is_pretransformed = false;
    const uint8_t* decl = GuestBytes(base, vdecl_addr);
    if (!decl) return false;
    const uint32_t count = ReadBeU32(decl + 24u);
    if (count == 0u || count > 32u) return false;
    const uint32_t first_word = ReadBeU32(decl + 52u);
    if (auto it = vdecl_cache_.find(vdecl_addr); it != vdecl_cache_.end()) {
      if (it->second.sig_count == count && it->second.sig_first_word == first_word) {
        out_elems = &it->second.elems;
        out_is_pretransformed = it->second.is_pretransformed;
        return true;
      }
    }
    if (vdecl_cache_.size() >= 256u) vdecl_cache_.clear();
    CachedVDecl parsed{};
    parsed.sig_count = count;
    parsed.sig_first_word = first_word;
    parsed.elems.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      const uint8_t* e = decl + 52u + i * 12u;
      ParsedVertexElem pe{};
      pe.stream = ReadBeU16(e + 0u);
      pe.offset = ReadBeU16(e + 2u);
      pe.type = ReadBeU32(e + 4u);
      pe.usage = e[9];
      pe.usage_index = e[10];
      if (pe.usage == kUsagePositionT) parsed.is_pretransformed = true;
      parsed.elems.push_back(pe);
    }
    auto [ins, _] = vdecl_cache_.insert_or_assign(vdecl_addr, std::move(parsed));
    out_elems = &ins->second.elems;
    out_is_pretransformed = ins->second.is_pretransformed;
    return true;
  }

  void EnsureFrameStarted() {
    if (!renderer_.is_ready() && !renderer_.Initialize(false)) return;
    if (!frame_begun_ && renderer_.is_ready()) {
      renderer_.BeginFrame(pending_clear_[0], pending_clear_[1], pending_clear_[2],
                           pending_clear_[3]);
      renderer_.SetViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3],
                            viewport_[4], viewport_[5]);
      frame_begun_ = true;
    }
  }

  void DispatchDraw(const uint8_t* base, uint32_t dev_addr, uint32_t xenos_prim, bool indexed,
                    uint32_t vertex_count, uint32_t start_vertex, int32_t base_vertex_index,
                    const uint8_t* raw_indices, uint32_t index_count, bool indices_32bit,
                    const uint8_t* up_ptr, uint32_t up_stride) {
    const uint64_t t0 = std::chrono::steady_clock::now().time_since_epoch().count();
    EnsureFrameStarted();
    const uint32_t target_f = GetNativeDiagFrame();
    const bool diag_frame = IsNativeDiagEnabled() &&
        (g_native_diag_oneshot_active.load(std::memory_order_relaxed) ||
         frame_counter_ == 2200u || frame_counter_ == 2400u ||
         (target_f != 0u && frame_counter_ >= target_f && frame_counter_ <= target_f + 150u &&
          ((frame_counter_ - target_f) % 15u) == 0u));
    if (!frame_begun_ || !base || vertex_count == 0u || vertex_count > kMaxVerticesPerDraw) {
      if (diag_frame) {
        REXLOG_INFO("[NativeDiag][Skip0] f={} begun={} vcnt={}", frame_counter_, frame_begun_ ? 1 : 0, vertex_count);
      }
      return;
    }

    const uint8_t* dev = GuestBytes(base, dev_addr);
    const uint32_t active_rt0 = dev ? ReadBeU32(dev + 12816u) : rt0_;
    if (active_rt0 != 0u && main_rt0_ == 0u && viewport_[2] >= 1200.0f && viewport_[3] >= 680.0f) {
      main_rt0_ = active_rt0;
    }
    const bool is_aux_rt = (active_rt0 != 0u && main_rt0_ != 0u && active_rt0 != main_rt0_);

    const uint32_t active_vdecl = dev ? ReadBeU32(dev + 12240u) : vdecl_addr_;
    const std::vector<ParsedVertexElem>* elems_ptr = nullptr;
    bool is_pretransformed = false;
    if (!GetParsedVertexDecl(base, active_vdecl ? active_vdecl : vdecl_addr_, elems_ptr,
                             is_pretransformed) ||
        !elems_ptr) {
      if (diag_frame || (IsNativeDiagEnabled() && diag_skip_logs_ < 16u)) {
        ++diag_skip_logs_;
        REXLOG_INFO("[NativeDiag][SkipDecl] f={} active_vdecl=0x{:08X} tracked=0x{:08X} rt0=0x{:08X}",
                    frame_counter_, active_vdecl, vdecl_addr_, active_rt0);
      }
      return;
    }
    const auto& elems = *elems_ptr;

    std::array<const uint8_t*, 16> stream_bases{};
    std::array<uint32_t, 16> stream_strides{};
    if (up_ptr != nullptr) {
      stream_bases[0] = up_ptr;
      stream_strides[0] = up_stride;
    } else {
      for (uint32_t s = 0; s < 16u; ++s) {
        if (streams_[s].gpu_addr && streams_[s].stride) {
          stream_bases[s] = GuestGpuPhysicalBytes(base, streams_[s].gpu_addr);
          stream_strides[s] = streams_[s].stride;
        }
      }
    }

    const ParsedVertexElem* pos_pe = nullptr;
    const ParsedVertexElem* uv_pe = nullptr;
    const ParsedVertexElem* col_pe = nullptr;
    for (const auto& pe : elems) {
      if ((pe.usage == kUsagePositionT || pe.usage == kUsagePosition) && pe.usage_index == 0 && !pos_pe)
        pos_pe = &pe;
      else if (pe.usage == kUsageTexCoord && pe.usage_index == 0 && !uv_pe)
        uv_pe = &pe;
      else if (pe.usage == kUsageColor && pe.usage_index == 0 && !col_pe)
        col_pe = &pe;
    }
    if (!pos_pe || pos_pe->stream >= 16u || !stream_bases[pos_pe->stream] ||
        !stream_strides[pos_pe->stream]) {
      if (diag_frame || (IsNativeDiagEnabled() && diag_skip_logs_ < 16u)) {
        ++diag_skip_logs_;
        REXLOG_INFO("[NativeDiag][SkipStream] f={} pos_pe={} stream={} base={} stride={}",
                    frame_counter_, pos_pe ? 1 : 0, pos_pe ? pos_pe->stream : 99u,
                    (pos_pe && pos_pe->stream < 16u && stream_bases[pos_pe->stream]) ? 1 : 0,
                    (pos_pe && pos_pe->stream < 16u) ? stream_strides[pos_pe->stream] : 0u);
      }
      return;
    }

    // Build triangle indices for TriangleList/Fan/Strip/QuadList/QuadStrip/RectangleList.
    const uint32_t src_count = indexed ? index_count : vertex_count;
    const uint32_t restart_sentinel = indices_32bit ? 0xFFFFFFFFu : 0xFFFFu;
    const int64_t idx_bias = indexed ? (int64_t(base_vertex_index) - int64_t(start_vertex)) : 0;
    if (indexed && raw_indices) {
      if (indices_32bit) {
        scratch_ib32_.resize(index_count);
        for (uint32_t i = 0; i < index_count; ++i) {
          const uint32_t r = ReadBeU32(raw_indices + size_t(i) * 4u);
          if (r == 0xFFFFFFFFu) { scratch_ib32_[i] = 0xFFFFFFFFu; continue; }
          const int64_t rel = int64_t(r) + idx_bias;
          scratch_ib32_[i] = (rel >= 0 && rel < vertex_count) ? uint32_t(rel) : 0xFFFFFFFFu;
        }
      } else {
        scratch_ib16_.resize(index_count);
        for (uint32_t i = 0; i < index_count; ++i) {
          const uint16_t r = ReadBeU16(raw_indices + size_t(i) * 2u);
          if (r == 0xFFFFu) { scratch_ib16_[i] = 0xFFFFu; continue; }
          const int64_t rel = int64_t(r) + idx_bias;
          scratch_ib16_[i] = (rel >= 0 && rel < vertex_count) ? uint16_t(rel) : 0xFFFFu;
        }
      }
    }
    auto get_idx = [&](uint32_t k) noexcept -> uint32_t {
      if (!indexed) return k;
      return indices_32bit ? scratch_ib32_[k] : scratch_ib16_[k];
    };

    const void* host_indices = nullptr;
    uint32_t out_index_count = indexed ? index_count : 0u;
    bool out_indices_32bit = indices_32bit;
    if (xenos_prim == 4u) {
      if (indexed && raw_indices) {
        scratch_expanded_ib32_.clear();
        for (uint32_t i = 0; i + 2u < index_count; i += 3u) {
          const uint32_t a = get_idx(i), b = get_idx(i + 1u), c = get_idx(i + 2u);
          if (a == restart_sentinel || b == restart_sentinel || c == restart_sentinel ||
              a >= vertex_count || b >= vertex_count || c >= vertex_count) continue;
          scratch_expanded_ib32_.push_back(a);
          scratch_expanded_ib32_.push_back(b);
          scratch_expanded_ib32_.push_back(c);
        }
        if (scratch_expanded_ib32_.empty()) return;
        out_index_count = uint32_t(scratch_expanded_ib32_.size());
        out_indices_32bit = true;
        host_indices = scratch_expanded_ib32_.data();
      }
    } else if (xenos_prim != 8u) {
      scratch_expanded_ib32_.clear();
      if (xenos_prim == 5u && src_count >= 3u) {
        const uint32_t i0 = get_idx(0);
        if (i0 < vertex_count && i0 != restart_sentinel) {
          for (uint32_t i = 1; i + 1u < src_count; ++i) {
            const uint32_t i1 = get_idx(i), i2 = get_idx(i + 1u);
            if (i1 >= vertex_count || i2 >= vertex_count) continue;
            scratch_expanded_ib32_.push_back(i0);
            scratch_expanded_ib32_.push_back(i1);
            scratch_expanded_ib32_.push_back(i2);
          }
        }
      } else if (xenos_prim == 6u && src_count >= 3u) {
        uint32_t run = 0, v0 = 0, v1 = 0;
        for (uint32_t i = 0; i < src_count; ++i) {
          const uint32_t v2 = get_idx(i);
          if ((indexed && v2 == restart_sentinel) || v2 >= vertex_count) { run = 0; continue; }
          if (run >= 2u && v0 != v1 && v1 != v2 && v0 != v2) {
            if ((run & 1u) == 0u) {
              scratch_expanded_ib32_.push_back(v0);
              scratch_expanded_ib32_.push_back(v1);
              scratch_expanded_ib32_.push_back(v2);
            } else {
              scratch_expanded_ib32_.push_back(v0);
              scratch_expanded_ib32_.push_back(v2);
              scratch_expanded_ib32_.push_back(v1);
            }
          }
          v0 = v1; v1 = v2; ++run;
        }
      } else if (xenos_prim == 13u && src_count >= 4u) {
        for (uint32_t i = 0; i + 3u < src_count; i += 4u) {
          const uint32_t i0 = get_idx(i), i1 = get_idx(i + 1u), i2 = get_idx(i + 2u),
                         i3 = get_idx(i + 3u);
          if (i0 >= vertex_count || i1 >= vertex_count || i2 >= vertex_count || i3 >= vertex_count)
            continue;
          scratch_expanded_ib32_.push_back(i0);
          scratch_expanded_ib32_.push_back(i1);
          scratch_expanded_ib32_.push_back(i2);
          scratch_expanded_ib32_.push_back(i0);
          scratch_expanded_ib32_.push_back(i2);
          scratch_expanded_ib32_.push_back(i3);
        }
      } else if (xenos_prim == 14u && src_count >= 4u) {
        for (uint32_t i = 0; i + 3u < src_count; i += 2u) {
          const uint32_t i0 = get_idx(i), i1 = get_idx(i + 1u), i2 = get_idx(i + 2u),
                         i3 = get_idx(i + 3u);
          if (i0 >= vertex_count || i1 >= vertex_count || i2 >= vertex_count || i3 >= vertex_count)
            continue;
          scratch_expanded_ib32_.push_back(i0);
          scratch_expanded_ib32_.push_back(i1);
          scratch_expanded_ib32_.push_back(i3);
          scratch_expanded_ib32_.push_back(i0);
          scratch_expanded_ib32_.push_back(i3);
          scratch_expanded_ib32_.push_back(i2);
        }
      } else {
        if (diag_frame || (IsNativeDiagEnabled() && diag_skip_logs_ < 16u)) {
          ++diag_skip_logs_;
          REXLOG_INFO("[NativeDiag][SkipPrim] f={} prim={} src_cnt={} aux={} rt0=0x{:08X}",
                      frame_counter_, xenos_prim, src_count, is_aux_rt ? 1 : 0, active_rt0);
        }
        return;
      }
      if (scratch_expanded_ib32_.empty()) return;
      out_index_count = uint32_t(scratch_expanded_ib32_.size());
      out_indices_32bit = true;
      host_indices = scratch_expanded_ib32_.data();
    }

    // Read blend / color mask / alpha test state from Peggle 2 device registers.
    uint32_t color_mask = 0xFu;
    uint32_t blend0 = 1u;
    bool blend_en = false;
    uint32_t c_src = 1u, c_dst = 0u;
    float hw_alpha_cut = 0.0f;
    UIBlendMode ui_blend = UIBlendMode::kOpaque;
    if (dev) {
      color_mask = ReadBeU32(dev + 10460u) & 0xFu;
      if (color_mask == 0u) {
        if (diag_frame || (IsNativeDiagEnabled() && diag_skip_logs_ < 16u)) {
          ++diag_skip_logs_;
          REXLOG_INFO("[NativeDiag][SkipMask0] f={} rt0=0x{:08X} aux={} v={}", frame_counter_, active_rt0, is_aux_rt ? 1 : 0, vertex_count);
        }
        return;
      }
      const uint32_t color_ctrl = ReadBeU32(dev + 10556u);
      if ((color_ctrl & 0x8u) != 0u) {
        const uint32_t alpha_func = color_ctrl & 0x7u;
        if (alpha_func == 0u) {
          if (diag_frame) REXLOG_INFO("[NativeDiag][SkipAlpha0] f={}", frame_counter_);
          return;
        }
        if (alpha_func == 4u || alpha_func == 6u) {
          const float aref = ReadBeF32(dev + 10500u);
          if (std::isfinite(aref)) {
            hw_alpha_cut = std::clamp(aref, 0.0f, 1.0f);
            if (alpha_func == 4u) {
              hw_alpha_cut = std::max(std::numeric_limits<float>::min(),
                                      std::nextafter(hw_alpha_cut, 2.0f));
            }
          }
        }
      }
      blend_en = (ReadBeU32(dev + 12284u) & 0x80000000u) != 0u;
      blend0 = ReadBeU32(dev + 10552u);
      c_src = blend0 & 0x1Fu;
      c_dst = (blend0 >> 8) & 0x1Fu;
      if ((color_mask & 0x7u) == 0u && (color_mask & 0x8u) != 0u) {
        ui_blend = UIBlendMode::kAlphaOnly;
        frame_wrote_alpha_mask_ = true;
      } else if (blend_en && c_src == 0u && c_dst == 1u && !(blend0 & 0x200000e0u)) {
        if (diag_frame || (IsNativeDiagEnabled() && diag_skip_logs_ < 16u)) {
          ++diag_skip_logs_;
          REXLOG_INFO("[NativeDiag][SkipZeroOne] f={} rt0=0x{:08X} v={}", frame_counter_, active_rt0, vertex_count);
        }
        return;
      } else if (!blend_en || (c_src == 1u && c_dst == 0u)) {
        ui_blend = UIBlendMode::kOpaque;
      } else if (c_src == 1u && c_dst == 7u) {
        ui_blend = UIBlendMode::kPremulAlpha;
      } else if (c_src == 1u && c_dst == 1u) {
        ui_blend = UIBlendMode::kAdditiveOne;
      } else if (c_dst == 1u) {
        ui_blend = UIBlendMode::kAdditive;
      } else if ((c_src == 8u && c_dst == 0u) || (c_src == 0u && c_dst == 4u)) {
        ui_blend = UIBlendMode::kMultiply;
      } else if (c_src == 0u && c_dst == 5u) {
        ui_blend = UIBlendMode::kZeroInvSrcColor;
      } else if (c_src == 0u && c_dst == 7u) {
        ui_blend = UIBlendMode::kZeroInvSrcAlpha;
      } else if (c_src == 10u && c_dst == 11u) {
        ui_blend = frame_wrote_alpha_mask_ ? UIBlendMode::kDstAlpha : UIBlendMode::kStraightAlpha;
      } else if (c_src == 11u && c_dst == 10u) {
        ui_blend = frame_wrote_alpha_mask_ ? UIBlendMode::kInvDstAlpha : UIBlendMode::kStraightAlpha;
      } else {
        ui_blend = UIBlendMode::kStraightAlpha;
      }
    }

    // Sync VS constants c0..c15 and PS constants c0..c3 directly from dev.
    if (dev) {
      for (uint32_t i = 0; i < 64u; ++i) {
        vs_consts_[i] = ReadBeF32(dev + 1920u + i * 4u);
      }
      for (uint32_t i = 0; i < 16u; ++i) {
        ps_consts_[i] = ReadBeF32(dev + 6016u + i * 4u);
      }
    }

    // Decode UI vertices cleanly.
    scratch_ui_.resize(vertex_count);
    auto elem_base = [&](const ParsedVertexElem* pe, uint32_t& out_str) -> const uint8_t* {
      if (!pe || pe->stream >= 16u || !stream_bases[pe->stream] || !stream_strides[pe->stream]) {
        out_str = 0u;
        return nullptr;
      }
      out_str = stream_strides[pe->stream];
      return stream_bases[pe->stream] + size_t(start_vertex) * out_str + pe->offset;
    };
    uint32_t pos_str = 0, uv_str = 0, col_str = 0;
    const uint8_t* pos_ptr = elem_base(pos_pe, pos_str);
    const uint8_t* uv_ptr = elem_base(uv_pe, uv_str);
    const uint8_t* col_ptr = elem_base(col_pe, col_str);
    const bool has_texcoord = (uv_ptr != nullptr);
    for (uint32_t v = 0; v < vertex_count; ++v) {
      UIVertex u{};
      u.pos[3] = 1.0f;
      u.col[0] = u.col[1] = u.col[2] = u.col[3] = 1.0f;
      if (pos_ptr) DecodeElementFloat4(pos_ptr + size_t(v) * pos_str, pos_pe->type, pos_pe->usage, u.pos);
      if (uv_ptr) {
        float tmp[4]{};
        DecodeElementFloat4(uv_ptr + size_t(v) * uv_str, uv_pe->type, uv_pe->usage, tmp);
        u.uv[0] = tmp[0]; u.uv[1] = tmp[1];
      }
      if (col_ptr) DecodeElementFloat4(col_ptr + size_t(v) * col_str, col_pe->type, col_pe->usage, u.col);
      if (is_pretransformed) {
        u.pos[0] -= viewport_[0];
        u.pos[1] -= viewport_[1];
      }
      scratch_ui_[v] = u;
    }

    // Read sampler 0/1/2/3 texture fetch constants from Peggle 2 dev (+1152 and +12920).
    uint32_t fetch[4][6]{};
    bool has_fetch[4]{};
    if (dev) {
      for (uint32_t s = 0; s < 4u; ++s) {
        const uint32_t ptex = ReadBeU32(dev + 12920u + s * 4u);
        if (ptex != 0u || textures_[s] != 0u) {
          for (int k = 0; k < 6; ++k) {
            fetch[s][k] = ReadBeU32(dev + 1152u + s * 24u + k * 4u);
          }
          has_fetch[s] = (fetch[s][1] & 0xFFFFF000u) != 0u;
        }
      }
    }

    SDL_GPUTexture* albedo = nullptr;
    GuestTextureDebugInfo tex_dbg{};
    bool is_bink_tex = false;
    bool clamp_uv = true;
    bool point_smp = false;
    if (has_fetch[0]) {
      // Detect planar Bink YCbCr (samplers 0, 1, 2 are half-res k_8 planes).
      if (has_fetch[1] && has_fetch[2]) {
        const uint32_t fw = (fetch[0][2] & 0x1FFFu) + 1u;
        const uint32_t fh = ((fetch[0][2] >> 13) & 0x1FFFu) + 1u;
        const uint32_t cw = (fetch[1][2] & 0x1FFFu) + 1u;
        const uint32_t ch = ((fetch[1][2] >> 13) & 0x1FFFu) + 1u;
        if ((fetch[0][1] & 0x3Fu) == 2u && (fetch[1][1] & 0x3Fu) == 2u &&
            (fetch[2][1] & 0x3Fu) == 2u && cw == (fw >> 1) && ch == (fh >> 1)) {
          if (SDL_GPUTexture* bink = renderer_.ResolveOrUploadBinkYCbCr(
                  base, fetch[0], fetch[1], fetch[2], has_fetch[3] ? fetch[3] : nullptr)) {
            albedo = bink;
            is_bink_tex = true;
            tex_dbg.decoded_ok = true;
            tex_dbg.width = fw;
            tex_dbg.height = fh;
            ui_blend = (blend_en && c_src == 6u && c_dst == 7u) ? UIBlendMode::kStraightAlpha
                                                                : UIBlendMode::kOpaque;
          }
        }
      }
      if (!is_bink_tex) {
        const uint32_t base0 = CanonicalGpuBase(fetch[0][1]);
        SDL_GPUTexture* rt_tex = IsResolvedRtBase(base0)
                                     ? renderer_.LookupResolvedSurfaceTexture(base0)
                                     : nullptr;
        if (rt_tex) {
          albedo = rt_tex;
          tex_dbg.base_addr = base0;
          tex_dbg.data_fmt = fetch[0][1] & 0x3Fu;
          tex_dbg.width = (fetch[0][2] & 0x1FFFu) + 1u;
          tex_dbg.height = ((fetch[0][2] >> 13) & 0x1FFFu) + 1u;
          tex_dbg.decoded_ok = true;
          if (diag_frame) {
            REXLOG_INFO("[NativeDiag][ResolvedSample] f={} base=0x{:08X} {}x{} vp=({:.0f}x{:.0f})",
                        frame_counter_, base0, tex_dbg.width, tex_dbg.height, viewport_[2], viewport_[3]);
          }
        } else {
          albedo = renderer_.ResolveOrUploadFetchConstant(base, fetch[0], &tex_dbg, textures_[0]);
          if (!tex_dbg.decoded_ok) {
            if (IsNativeDiagEnabled() && diag_badtex_logs_ < 120u && fetch[0][1] != 0u) {
              ++diag_badtex_logs_;
              REXLOG_INFO("[NativeDiag][BadTex] f={} texObj=0x{:08X} f0=0x{:08X} f1=0x{:08X} f2=0x{:08X} f3=0x{:08X} f4=0x{:08X} f5=0x{:08X} w={} h={} fmt={}",
                          frame_counter_, textures_[0], fetch[0][0], fetch[0][1], fetch[0][2], fetch[0][3], fetch[0][4], fetch[0][5],
                          tex_dbg.width, tex_dbg.height, tex_dbg.data_fmt);
            }
            albedo = nullptr;
          }
        }
        const uint32_t clamp_x = (fetch[0][0] >> 10) & 0x7u;
        const uint32_t clamp_y = (fetch[0][0] >> 13) & 0x7u;
        clamp_uv = (clamp_x >= 2u || clamp_y >= 2u);
        const uint32_t mag_f = (fetch[0][4] >> 21) & 0x3u;
        point_smp = (mag_f == 0u && !clamp_uv && tex_dbg.width <= 128u);
      }
    }

    Pass1VSConst vs_c{};
    const float vp_w = (viewport_[2] > 1.0f) ? viewport_[2] : 1280.0f;
    const float vp_h = (viewport_[3] > 1.0f) ? viewport_[3] : 720.0f;
    vs_c.inv_viewport[0] = 2.0f / vp_w;
    vs_c.inv_viewport[1] = -2.0f / vp_h;
    vs_c.inv_viewport[2] = -1.0f;
    vs_c.color_scale[0] = vs_c.color_scale[1] = vs_c.color_scale[2] = vs_c.color_scale[3] = 1.0f;

    float max_abs_xy = 0.0f, min_x = 1e9f, max_x = -1e9f, min_y = 1e9f, max_y = -1e9f;
    for (const auto& u : scratch_ui_) {
      max_abs_xy = std::max({max_abs_xy, std::fabs(u.pos[0]), std::fabs(u.pos[1])});
      min_x = std::min(min_x, u.pos[0]); max_x = std::max(max_x, u.pos[0]);
      min_y = std::min(min_y, u.pos[1]); max_y = std::max(max_y, u.pos[1]);
    }
    const bool is_fullscreen_ndc =
        vertex_count <= 8u && max_abs_xy <= 1.02f && min_x <= -0.99f && max_x >= 0.99f &&
        min_y <= -0.99f && max_y >= 0.99f;

    if (is_pretransformed || xenos_prim == 8u || (is_bink_tex && is_fullscreen_ndc)) {
      vs_c.inv_viewport[3] = is_fullscreen_ndc ? 0.0f : 1.0f;
    } else {
      float mat_out[16]{};
      bool found = ValidateAndPrepare2DMatrix(&vs_consts_[0], scratch_ui_, vp_w, vp_h, mat_out) ||
                   ValidateAndPrepare2DMatrix3x4(&vs_consts_[0], scratch_ui_, vp_w, vp_h, mat_out) ||
                   ValidateAndSelect2DPerspMatrix(vs_consts_, scratch_ui_, mat_out);
      if (found) {
        std::memcpy(vs_c.vs_user, mat_out, sizeof(mat_out));
        vs_c.inv_viewport[3] = -1.0f;
      } else {
        vs_c.inv_viewport[3] = is_fullscreen_ndc ? 0.0f : 1.0f;
      }
    }

    if (xenos_prim == 8u) {
      scratch_expanded_ib32_.clear();
      for (uint32_t i = 0; i + 2u < src_count; i += 3u) {
        const uint32_t i0 = get_idx(i), i1 = get_idx(i + 1u), i2 = get_idx(i + 2u);
        if (i0 >= vertex_count || i1 >= vertex_count || i2 >= vertex_count) continue;
        auto dist2 = [&](uint32_t a, uint32_t b) {
          const float dx = scratch_ui_[b].pos[0] - scratch_ui_[a].pos[0];
          const float dy = scratch_ui_[b].pos[1] - scratch_ui_[a].pos[1];
          return dx * dx + dy * dy;
        };
        const float d12 = dist2(i1, i2), d20 = dist2(i2, i0), d01 = dist2(i0, i1);
        uint32_t ip = i0, ia = i1, ib = i2;
        if (d20 >= d12 && d20 >= d01) { ip = i1; ia = i2; ib = i0; }
        else if (d01 >= d12 && d01 >= d20) { ip = i2; ia = i0; ib = i1; }
        UIVertex v3 = scratch_ui_[ip];
        for (int c = 0; c < 4; ++c) {
          v3.pos[c] = scratch_ui_[ia].pos[c] + scratch_ui_[ib].pos[c] - scratch_ui_[ip].pos[c];
          v3.col[c] = std::clamp(
              scratch_ui_[ia].col[c] + scratch_ui_[ib].col[c] - scratch_ui_[ip].col[c], 0.0f, 1.0f);
        }
        for (int c = 0; c < 2; ++c) {
          v3.uv[c] = scratch_ui_[ia].uv[c] + scratch_ui_[ib].uv[c] - scratch_ui_[ip].uv[c];
        }
        const uint32_t i3 = uint32_t(scratch_ui_.size());
        scratch_ui_.push_back(v3);
        scratch_expanded_ib32_.push_back(ip);
        scratch_expanded_ib32_.push_back(ia);
        scratch_expanded_ib32_.push_back(ib);
        scratch_expanded_ib32_.push_back(ia);
        scratch_expanded_ib32_.push_back(ib);
        scratch_expanded_ib32_.push_back(i3);
      }
      if (scratch_expanded_ib32_.empty()) return;
      out_index_count = uint32_t(scratch_expanded_ib32_.size());
      out_indices_32bit = true;
      host_indices = scratch_expanded_ib32_.data();
    }

    Pass1PSConst ps_c{};
    ps_c.tint[0] = ps_c.tint[1] = ps_c.tint[2] = ps_c.tint[3] = 1.0f;
    ps_c.tex_flags[0] = (albedo != nullptr && has_texcoord) ? 1.0f : 0.0f;
    ps_c.tex_flags[1] = hw_alpha_cut;
    if (!is_bink_tex && (!col_ptr || !albedo || tex_dbg.is_monochrome) && ps_consts_[3] > 0.0f &&
        std::all_of(ps_consts_.begin(), ps_consts_.begin() + 4,
                    [](float f) { return f >= 0.0f && f <= 1.0f; })) {
      std::copy_n(ps_consts_.begin(), 4, ps_c.tint);
    }

    const uint32_t swizzle = (fetch[0][3] >> 1) & 0xFFFu;
    const bool inv_mask = blend_en && c_src == 0u && c_dst == 5u && albedo &&
        (tex_dbg.data_fmt == 8u || tex_dbg.data_fmt == 59u ||
         (tex_dbg.data_fmt == 2u && (swizzle == 0444u || swizzle == 0555u)));
    if (inv_mask) ui_blend = UIBlendMode::kZeroInvSrcAlpha;
    const uint32_t guest_ctrl = blend_en ? (inv_mask ? ((blend0 & ~0x1F00u) | (7u << 8)) : blend0)
                                         : 0u;

    if (diag_frame) {
      REXLOG_INFO(
          "[NativeDiag] f={} aux={} rt0=0x{:08X} vp=({:.0f}x{:.0f}) prim={} idx={}/{} v={} p0=({:.1f},{:.1f},{:.1f}) uv0=({:.3f},{:.3f}) tex=(0x{:08X} {}x{} fmt={} tiled={} p={} end={} dim={} swz=0x{:X} ok={} mono={}) blend={} b0=0x{:08X} mask=0x{:X} c0=({:.2f},{:.2f},{:.2f},{:.2f}) tint=({:.2f},{:.2f},{:.2f},{:.2f}) tfx=({:.1f},{:.2f}) mode={:.0f}",
          frame_counter_, is_aux_rt ? 1 : 0, active_rt0, vp_w, vp_h, xenos_prim,
          indexed ? 1 : 0, out_index_count, scratch_ui_.size(),
          scratch_ui_[0].pos[0], scratch_ui_[0].pos[1], scratch_ui_[0].pos[2],
          scratch_ui_[0].uv[0], scratch_ui_[0].uv[1],
          fetch[0][1], tex_dbg.width, tex_dbg.height, tex_dbg.data_fmt,
          tex_dbg.tiled, tex_dbg.pitch_px, tex_dbg.endian, tex_dbg.dim, swizzle,
          tex_dbg.decoded_ok ? 1 : 0, tex_dbg.is_monochrome ? 1 : 0,
          uint32_t(ui_blend), blend0, color_mask,
          scratch_ui_[0].col[0], scratch_ui_[0].col[1], scratch_ui_[0].col[2], scratch_ui_[0].col[3],
          ps_c.tint[0], ps_c.tint[1], ps_c.tint[2], ps_c.tint[3],
          ps_c.tex_flags[0], ps_c.tex_flags[1], vs_c.inv_viewport[3]);
    }

    if (is_aux_rt) {
      renderer_.RecordAuxUIDraw(active_rt0, scratch_ui_.data(), uint32_t(scratch_ui_.size()),
                                host_indices, out_index_count, out_indices_32bit, vs_c, ps_c,
                                albedo, ui_blend, clamp_uv, point_smp, guest_ctrl, color_mask);
    } else {
      renderer_.SubmitUIDraw(scratch_ui_.data(), uint32_t(scratch_ui_.size()), host_indices,
                             out_index_count, out_indices_32bit, vs_c, ps_c, albedo, ui_blend,
                             clamp_uv, point_smp, guest_ctrl, color_mask);
    }
    const uint64_t t1 = std::chrono::steady_clock::now().time_since_epoch().count();
    renderer_.AddDecodeCpuNs(t1 - t0);
  }

  struct CachedVDecl {
    uint32_t sig_count = 0;
    uint32_t sig_first_word = 0;
    std::vector<ParsedVertexElem> elems;
    bool is_pretransformed = false;
  };
  struct ResolvedRtEntry {
    uint32_t base = 0;
  };

  NativeRenderer& renderer_;
  std::mutex mutex_;
  std::atomic<bool> was_active_{false};
  bool frame_begun_ = false;
  bool frame_wrote_alpha_mask_ = false;
  uint32_t frame_counter_ = 0;
  float pending_clear_[4]{0.0f, 0.0f, 0.0f, 1.0f};
  float viewport_[6]{0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f};
  uint32_t rt0_ = 0;
  uint32_t main_rt0_ = 0;
  uint32_t ib_addr_ = 0;
  uint32_t vdecl_addr_ = 0;
  std::array<uint32_t, 32> textures_{};
  std::array<StreamBinding, 16> streams_{};
  std::array<float, 256 * 4> vs_consts_{};
  std::array<float, 256 * 4> ps_consts_{};
  std::unordered_map<uint32_t, CachedVDecl> vdecl_cache_;
  std::array<ResolvedRtEntry, 64> resolved_rt_bases_{};
  uint32_t resolved_rt_head_ = 0;
  uint32_t diag_aux_logs_ = 0;
  uint32_t diag_res_logs_ = 0;
  uint32_t diag_skip_logs_ = 0;
  uint32_t diag_badtex_logs_ = 0;

  std::vector<UIVertex> scratch_ui_;
  std::vector<uint32_t> scratch_ib32_;
  std::vector<uint16_t> scratch_ib16_;
  std::vector<uint32_t> scratch_expanded_ib32_;
};

}  // namespace

void NotifyNativeRendererToggle() noexcept {
  NativeD3D9StateTracker::Instance().NotifyToggle();
}

void OnGuestDeviceSwap(PPCContext&, uint8_t* base) {
  NativeD3D9StateTracker::Instance().OnSwap(base);
}

void ShutdownGlobalNativeRenderer() noexcept {
  NativeD3D9StateTracker::Instance().Shutdown();
}

void TriggerNativeDiagOneShot() noexcept {
  if (IsNativeDiagEnabled()) {
    g_native_diag_oneshot_req.store(true, std::memory_order_release);
  }
}

}  // namespace peggle2::native_renderer

// ---------------------------------------------------------------------------
// Peggle 2 D3D9 Guest Function Overrides
// ---------------------------------------------------------------------------
extern "C" REX_FUNC(sub_8261AAA8) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetViewport(
      static_cast<float>(ctx.f1.f64), static_cast<float>(ctx.f2.f64),
      static_cast<float>(ctx.f3.f64), static_cast<float>(ctx.f4.f64),
      static_cast<float>(ctx.f5.f64), static_cast<float>(ctx.f6.f64));
  __imp__sub_8261AAA8(ctx, base);
}

extern "C" REX_FUNC(sub_8261AE40) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetRenderTarget(ctx.r4.u32,
                                                                                 ctx.r5.u32);
  __imp__sub_8261AE40(ctx, base);
}

extern "C" REX_FUNC(sub_8261B1D0) {
  REX_FUNC_PROLOGUE();
  __imp__sub_8261B1D0(ctx, base);
}

extern "C" REX_FUNC(sub_8261D0A0) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetTexture(ctx.r4.u32,
                                                                            ctx.r5.u32);
  __imp__sub_8261D0A0(ctx, base);
}

extern "C" REX_FUNC(sub_8261A500) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetStreamSource(
      base, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  __imp__sub_8261A500(ctx, base);
}

extern "C" REX_FUNC(sub_8261A6A8) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetIndices(ctx.r4.u32);
  __imp__sub_8261A6A8(ctx, base);
}

extern "C" REX_FUNC(sub_82613570) {
  REX_FUNC_PROLOGUE();
  const uint32_t dev_addr = ctx.r3.u32;
  __imp__sub_82613570(ctx, base);
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetVertexDeclaration(
      dev_addr + 12568u);
}

extern "C" REX_FUNC(sub_82611B58) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnSetVertexDeclaration(ctx.r4.u32);
  __imp__sub_82611B58(ctx, base);
}

extern "C" REX_FUNC(sub_8261EE00) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnClear(ctx.r3.u32, ctx.r6.u32,
                                                                       ctx.r7.u32);
  __imp__sub_8261EE00(ctx, base);
}

extern "C" REX_FUNC(sub_8261F310) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::ScopedResolveGuard guard;
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnResolve(base, ctx.r4.u32, true);
  __imp__sub_8261F310(ctx, base);
}

extern "C" REX_FUNC(sub_82622140) {
  REX_FUNC_PROLOGUE();
  const uint32_t dest_tex = ctx.r6.u32;
  peggle2::native_renderer::ScopedResolveGuard guard;
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnResolve(base, dest_tex, false, "pre");
  __imp__sub_82622140(ctx, base);
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnResolve(base, dest_tex, false, "post");
}

extern "C" REX_FUNC(sub_826221A0) {
  REX_FUNC_PROLOGUE();
  const uint32_t dev = ctx.r3.u32;
  const uint32_t prim = ctx.r4.u32;
  const uint32_t vcnt = ctx.r5.u32;
  const uint32_t stride = ctx.r6.u32;
  __imp__sub_826221A0(ctx, base);
  if (peggle2::native_renderer::t_resolve_depth == 0 &&
      peggle2::native_renderer::t_draw_up_depth == 0 && ctx.r3.u32 != 0u &&
      peggle2::native_renderer::IsNativeRendererActive()) {
    peggle2::native_renderer::t_pending_begin = {true, dev, prim, vcnt, stride, ctx.r3.u32};
  }
}

extern "C" REX_FUNC(sub_82622190) {
  REX_FUNC_PROLOGUE();
  if (peggle2::native_renderer::t_resolve_depth == 0 &&
      peggle2::native_renderer::t_draw_up_depth == 0 &&
      peggle2::native_renderer::t_pending_begin.active) {
    const auto p = peggle2::native_renderer::t_pending_begin;
    peggle2::native_renderer::t_pending_begin.active = false;
    peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnDrawVerticesUP(
        base, p.dev_addr, p.prim_type, p.vertex_count, p.alloc_addr, p.stride);
  }
  __imp__sub_82622190(ctx, base);
}

extern "C" REX_FUNC(sub_82622660) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::ScopedDrawUpGuard guard;
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnDrawVerticesUP(
      base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  __imp__sub_82622660(ctx, base);
}

extern "C" REX_FUNC(sub_826226A8) {
  REX_FUNC_PROLOGUE();
  peggle2::native_renderer::NativeD3D9StateTracker::Instance().OnDrawIndexedVertices(
      base, ctx.r3.u32, ctx.r4.u32, ctx.r5.s32, ctx.r6.u32, ctx.r7.u32);
  __imp__sub_826226A8(ctx, base);
}

#endif
