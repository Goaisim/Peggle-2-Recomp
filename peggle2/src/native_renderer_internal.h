#pragma once

#include <rex/platform.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#if !REX_PLATFORM_IOS
#include <SDL3/SDL.h>
#endif

namespace peggle2::native_renderer::detail {

#if REX_PLATFORM_IOS
struct Texture;
struct MetalState;
struct Viewport { float x, y, w, h, min_depth, max_depth; };
struct Scissor { int x, y, w, h; };
#else
using Texture = SDL_GPUTexture;
using Viewport = SDL_GPUViewport;
using Scissor = SDL_Rect;
#endif

enum class UIBlendMode : uint8_t {
  kOpaque = 0,
  kStraightAlpha = 1,
  kPremulAlpha = 2,
  kAdditive = 3,
  kAdditiveOne = 4,
  kMultiply = 5,
  kZeroInvSrcAlpha = 6,
  kZeroInvSrcColor = 7,
  kDstAlpha = 8,
  kInvDstAlpha = 9,
  kAlphaOnly = 10,
};

struct alignas(4) UIVertex {
  float pos[4];
  float uv[2];
  float col[4];
};
static_assert(sizeof(UIVertex) == 40);

struct alignas(16) Pass1VSConst {
  float inv_viewport[4];
  float color_scale[4];
  float vs_user[6][4];
};
static_assert(sizeof(Pass1VSConst) == 128);

struct alignas(16) Pass1PSConst {
  float tint[4];
  float tex_flags[4];
};
static_assert(sizeof(Pass1PSConst) == 32);

struct alignas(16) FsrConst {
  float src_info[4];
  float dst_info[4];
};
static_assert(sizeof(FsrConst) == 32);

struct GuestTextureDebugInfo {
  uint32_t guest_tex_addr = 0;
  uint32_t base_addr = 0;
  uint32_t data_fmt = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t tiled = 0;
  uint32_t pitch_px = 0;
  uint32_t endian = 0;
  uint32_t dim = 0;
  float avg_luma = 0.0f;
  float avg_chroma = 0.0f;
  bool is_monochrome = false;
  bool decoded_ok = false;
};

class NativeRenderer {
 public:
  static constexpr uint32_t kVertexBufferCapacity = 16u * 1024u * 1024u;
  static constexpr uint32_t kIndexBufferCapacity = 4u * 1024u * 1024u;
  static constexpr uint32_t kTextureUploadCapacity = 4u * 1024u * 1024u;
  static constexpr uint32_t kAsyncReadbackSlots = 3u;

  bool Initialize(bool debug_mode = false);
  void Shutdown();

#if REX_PLATFORM_IOS
  bool is_ready() const noexcept { return device_ != nullptr; }
  bool pipelines_ready() const noexcept { return is_ready(); }
#else
  bool is_ready() const noexcept { return device_ != nullptr && !init_failed_ && pipelines_ready(); }
  bool pipelines_ready() const noexcept { return pipe_pass1_ui_[0] != nullptr; }
#endif
  uint32_t Draws2D() const noexcept { return frame_pass1_draws_; }
  uint32_t target_width() const noexcept { return target_width_; }
  uint32_t target_height() const noexcept { return target_height_; }
  uint32_t frame_counter() const noexcept { return frame_counter_; }
  bool PresentMainPass() const noexcept { return present_main_; }

  bool BeginFrame(float clear_r, float clear_g, float clear_b, float clear_a);
  void SetClearColor(float clear_r, float clear_g, float clear_b, float clear_a) noexcept {
    clear_color_[0] = clear_r;
    clear_color_[1] = clear_g;
    clear_color_[2] = clear_b;
    clear_color_[3] = clear_a;
  }
  void SetViewport(float x, float y, float w, float h, float min_z, float max_z);
  bool SetScissor(bool enabled, const int32_t rect[4]) noexcept;

  void SubmitUIDraw(const UIVertex* vertices, uint32_t vertex_count, const void* indices,
                    uint32_t index_count, bool indices_32bit, const Pass1VSConst& vs_const,
                    const Pass1PSConst& ps_const, Texture* albedo_tex, UIBlendMode blend,
                    bool clamp_uv, bool force_point_sampler = false,
                    uint32_t guest_blend_control = 0, uint32_t guest_color_mask = 0xFu);

  void ClearAuxUISurface(uint32_t target, float clear_r, float clear_g, float clear_b,
                         float clear_a) noexcept;
  void RecordAuxUIDraw(uint32_t target, const UIVertex* vertices, uint32_t vertex_count,
                       const void* indices, uint32_t index_count, bool indices_32bit,
                       const Pass1VSConst& vs_const, const Pass1PSConst& ps_const,
                       Texture* albedo_tex, UIBlendMode blend, bool clamp_uv,
                       bool force_point_sampler = false, uint32_t guest_blend_control = 0,
                       uint32_t guest_color_mask = 0xFu);
  void CaptureUISurface(uint32_t target, uint32_t phys_base, uint32_t guest_w,
                        uint32_t guest_h) noexcept;
  Texture* LookupResolvedSurfaceTexture(uint32_t phys_base) const noexcept;

  Texture* ResolveOrUploadGuestTexture(const uint8_t* base, uint32_t guest_tex_addr,
                                              GuestTextureDebugInfo* out_info = nullptr);
  Texture* ResolveOrUploadFetchConstant(const uint8_t* base, const uint32_t f[6],
                                               GuestTextureDebugInfo* out_info = nullptr,
                                               uint32_t guest_tex_addr = 0);
  Texture* ResolveOrUploadBinkYCbCr(const uint8_t* base, const uint32_t fetch_y[6],
                                           const uint32_t fetch_cr[6], const uint32_t fetch_cb[6],
                                           const uint32_t* fetch_a);

  void EndFrameAndPresent();
  void ClearTextureCache();
  void PublishTelemetry(bool active, bool bypass_requested, bool bypass_effective,
                        const char* fallback_reason) const;

  bool CopyLatestFrameRgba8(uint64_t& in_out_seq, uint32_t& out_w, uint32_t& out_h,
                            std::vector<uint8_t>& out_rgba8);

  void AddDecodeCpuNs(uint64_t ns) noexcept { frame_cpu_ns_ += ns; }

 private:
#if !REX_PLATFORM_IOS
  struct BlendSpec {
    bool blend;
    SDL_GPUBlendFactor sc, dc, sa, da;
    bool use_mask;
    SDL_GPUColorComponentFlags mask;
    SDL_GPUBlendOp color_op = SDL_GPU_BLENDOP_ADD;
    SDL_GPUBlendOp alpha_op = SDL_GPU_BLENDOP_ADD;
  };
#endif

  struct QueuedDraw {
    uint32_t vb_offset = 0;
    uint32_t ib_offset = 0;
    uint32_t vertex_count = 0;
    uint32_t index_count = 0;
    bool indexed = false;
    bool indices_32bit = false;
    bool clamp_uv = false;
    bool force_point_sampler = false;
    uint32_t vs_const_offset = 0;
    uint32_t vs_const_size = 0;
    uint32_t ps_const_offset = 0;
    uint32_t ps_const_size = 0;
    Texture* albedo_tex = nullptr;
    UIBlendMode ui_blend = UIBlendMode::kOpaque;
    uint32_t guest_blend_control = 0;
    uint32_t guest_color_mask = 0xFu;
    Viewport viewport{};
    Scissor scissor{};
  };

  struct UISurface {
    uint32_t source = 0;
    bool has_clear = false;
    float clear_color[4]{0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<QueuedDraw> draws;
  };

  struct ResolvedSurfaceTarget {
    Texture* color_tex = nullptr;
    Texture* depth_tex = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
  };

  struct ResolvedSurfaceJob {
    uint32_t phys_base = 0;
    bool has_clear = false;
    float clear_color[4]{0.0f, 0.0f, 0.0f, 1.0f};
    std::vector<QueuedDraw> draws;
  };

  struct GuestTextureKey {
    uint32_t base_addr = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t data_fmt = 0;
    uint32_t tiled = 0;
    uint32_t pitch_px = 0;
    uint32_t swizzle = 0;
    uint32_t endian = 0;
    uint32_t f0_flags = 0;

    bool operator==(const GuestTextureKey&) const noexcept = default;
  };

  struct GuestTextureKeyHash {
    size_t operator()(const GuestTextureKey& k) const noexcept {
      uint64_t h = uint64_t(k.base_addr) * 0x9E3779B97F4A7C15ULL;
      h ^= uint64_t(k.width) << 32 | k.height;
      h ^= uint64_t(k.data_fmt) << 16 ^ (uint64_t(k.tiled) << 8) ^ k.endian;
      h ^= uint64_t(k.pitch_px) << 40 ^ (uint64_t(k.swizzle) << 20) ^ k.f0_flags;
      h ^= h >> 33;
      h *= 0xff51afd7ed558ccdULL;
      h ^= h >> 33;
      return static_cast<size_t>(h);
    }
  };

  struct CachedGuestTexture {
    Texture* texture = nullptr;
    uint32_t last_used_frame = 0;
    uint32_t last_checked_frame = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t content_hash = 0;
    uint64_t hd_pending_key = 0;
    uint32_t hd_guest_w = 0;
    uint32_t hd_guest_h = 0;
    bool hd_upgraded = false;
    bool compressed = false;
    float avg_luma = 0.0f;
    float avg_chroma = 0.0f;
    bool is_monochrome = false;
    bool failed = false;
  };

  struct PendingTexUpload {
    Texture* tex = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t offset = 0;
    bool generate_mips = false;
  };

#if !REX_PLATFORM_IOS
  struct AsyncFrameSlot {
    SDL_GPUTransferBuffer* download_tb = nullptr;
    uint32_t download_tb_bytes = 0;
    SDL_GPUFence* fence = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    bool has_download = false;
  };

  SDL_GPUShader* LoadCompiledShader(std::string_view stem, SDL_GPUShaderStage stage,
                                    uint32_t num_samplers, uint32_t num_uniform_buffers,
                                    const char* dxil_entry = nullptr);
  SDL_GPUGraphicsPipeline* BuildUIPipelineVariant(SDL_GPUShader* vs, SDL_GPUShader* fs,
                                                  const BlendSpec& bs);
  SDL_GPUGraphicsPipeline* BuildFullscreenPipeline(SDL_GPUShader* vs, SDL_GPUShader* fs);
  SDL_GPUGraphicsPipeline* GuestUIPipeline(uint32_t control, uint32_t mask);

  bool CreateOffscreenTargetsAndFallback();
  bool ResizeRenderTargets(uint32_t new_render_w, uint32_t new_render_h, uint32_t new_out_w,
                           uint32_t new_out_h, bool need_fsr_easu, bool need_fsr_rcas);
  bool CreatePassPipelines();
#endif
  bool EnsureTextureUploadBuffer(uint32_t needed_bytes);
  bool EnqueueAuxDraw(std::vector<QueuedDraw>& dst_list, const UIVertex* vertices,
                      uint32_t vertex_count, const void* indices, uint32_t index_count,
                      bool indices_32bit, const Pass1VSConst& vs_const,
                      const Pass1PSConst& ps_const, Texture* albedo_tex,
                      UIBlendMode blend, bool clamp_uv, bool force_point_sampler,
                      uint32_t guest_blend_control, uint32_t guest_color_mask);
#if REX_PLATFORM_IOS
  MetalState* device_ = nullptr;
  Texture* white_texture_ = nullptr;
  Texture* fallback_checker_tex_ = nullptr;
  bool SupportsBC() const;
  Texture* UploadBC(const uint8_t* blocks, uint32_t width, uint32_t height, bool bc1);
  Texture* UploadTexture(uint32_t width, uint32_t height, const std::vector<uint8_t>& pixels);
  Texture* UploadVideo(uint32_t width, uint32_t height, bool alpha);
  bool PrepareTargets(uint32_t width, uint32_t height);
  bool PrepareAux(ResolvedSurfaceTarget& target, uint32_t width, uint32_t height);
  bool use_point_ = false;
  void FlushPendingTextureReleases();
#else
  void RenderDrawListToPass(SDL_GPUCommandBuffer* cmd, SDL_GPURenderPass* rp,
                            const std::vector<QueuedDraw>& draws, uint32_t pass_w,
                            uint32_t pass_h);
  void DrainCompletedSlot(AsyncFrameSlot& slot, bool wait = false);
  void FlushPendingTextureReleases();
  void ReleaseResolvedSurfaces();
  void ReleaseGpuResources();
  void ReleaseRenderTargetResources();

  SDL_GPUDevice* device_ = nullptr;
  SDL_GPUShaderFormat sdl_shader_fmt_ = SDL_GPU_SHADERFORMAT_INVALID;
  const char* driver_name_ = "";
  const char* shader_format_name_ = "";
  std::string last_error_;
  bool init_failed_ = false;

  SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
  Texture* offscreen_color_ = nullptr;
  Texture* offscreen_depth_ = nullptr;
  Texture* fsr_easu_color_ = nullptr;
  Texture* fsr_output_color_ = nullptr;
  Texture* white_texture_ = nullptr;
  Texture* fallback_checker_tex_ = nullptr;

  SDL_GPUBuffer* vertex_buffer_ = nullptr;
  SDL_GPUBuffer* index_buffer_ = nullptr;
  SDL_GPUTransferBuffer* frame_upload_tb_ = nullptr;
  SDL_GPUTransferBuffer* tex_upload_tb_ = nullptr;
  uint32_t tex_upload_tb_bytes_ = 0;

  SDL_GPUSampler* linear_sampler_ = nullptr;
  SDL_GPUSampler* linear_wrap_sampler_ = nullptr;
  SDL_GPUSampler* point_sampler_ = nullptr;
  SDL_GPUSampler* point_wrap_sampler_ = nullptr;

  SDL_GPUShader* ui_vs_ = nullptr;
  SDL_GPUShader* ui_fs_ = nullptr;
  std::array<SDL_GPUGraphicsPipeline*, 11> pipe_pass1_ui_{};
  std::unordered_map<uint64_t, SDL_GPUGraphicsPipeline*> guest_ui_pipelines_;

  SDL_GPUShader* fsr_vs_ = nullptr;
  SDL_GPUShader* fsr_easu_ps_ = nullptr;
  SDL_GPUShader* fsr_rcas_ps_ = nullptr;
  SDL_GPUGraphicsPipeline* pipe_fsr_easu_ = nullptr;
  SDL_GPUGraphicsPipeline* pipe_fsr_rcas_ = nullptr;
#endif

  uint32_t target_width_ = 1280;
  uint32_t target_height_ = 720;
  uint32_t output_width_ = 1280;
  uint32_t output_height_ = 720;
  Viewport current_viewport_{0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, 1.0f};
  Scissor current_scissor_{0, 0, 1280, 720};

  bool frame_open_ = false;
  bool present_main_ = true;
  uint32_t present_phase_ = 59;  // Show the first frame, then distribute drops.
  float clear_color_[4]{0.0f, 0.0f, 0.0f, 1.0f};
  uint32_t frame_counter_ = 0;
  uint32_t frame_pass1_draws_ = 0;
  uint32_t frame_fallback_draws_ = 0;
  uint64_t frame_uploaded_const_bytes_ = 0;
  uint64_t last_hd_generation_ = 0;

  std::vector<QueuedDraw> queued_draws_;
  std::array<UISurface, 8> ui_surfaces_{};
  std::vector<ResolvedSurfaceJob> resolved_surface_jobs_;
  size_t resolved_job_count_ = 0;
  std::unordered_map<uint32_t, ResolvedSurfaceTarget> resolved_surfaces_;
#if REX_PLATFORM_IOS
  struct MappedGeometry {
    uint8_t* bytes = nullptr;
    size_t used = 0;
    size_t size() const { return used; }
    uint8_t* data() const { return bytes; }
    void resize(size_t count) { used = count; }
    void clear() { used = 0; }
  };
  MappedGeometry staging_vb_, staging_ib_;
#else
  std::vector<uint8_t> staging_vb_;
  std::vector<uint8_t> staging_ib_;
#endif
  std::vector<uint8_t> staging_consts_;
  std::vector<uint8_t> tex_upload_staging_;
  std::vector<PendingTexUpload> pending_tex_uploads_;
  std::vector<Texture*> pending_release_textures_;
  std::vector<uint8_t> tex_decode_scratch_;
  std::unordered_map<GuestTextureKey, CachedGuestTexture, GuestTextureKeyHash> tex_cache_;
  uint64_t last_hd_sig_ = 0;

  Texture* bink_tex_ = nullptr;
  uint32_t bink_w_ = 0;
  uint32_t bink_h_ = 0;
  uint32_t bink_last_frame_id_ = 0;
  uint64_t bink_last_key_ = 0;
  std::vector<uint8_t> bink_y_;
  std::vector<uint8_t> bink_cr_;
  std::vector<uint8_t> bink_cb_;
  std::vector<uint8_t> bink_a_;
  std::vector<uint8_t> bink_rgba_;

#if !REX_PLATFORM_IOS
  std::array<AsyncFrameSlot, kAsyncReadbackSlots> async_slots_{};
  uint32_t next_slot_ = 0;
  uint64_t drain_ns_ = 0;
  mutable std::mutex latest_frame_mutex_;
  std::vector<uint8_t> latest_rgba8_;
  std::vector<uint8_t> sw_rgbl_;
  uint32_t latest_w_ = 0;
  uint32_t latest_h_ = 0;
  uint64_t latest_seq_ = 0;

#endif
  uint64_t frame_cpu_ns_ = 0;
  float smoothed_cpu_ms_ = 0.0f;
  float smoothed_gpu_ms_ = 0.0f;
};

void ComputeTargetAndOutputResolution(uint32_t& out_render_w, uint32_t& out_render_h,
                                      uint32_t& out_final_w, uint32_t& out_final_h,
                                      bool& out_use_fsr, float& out_fsr_sharp,
                                      bool& out_point_filter) noexcept;

NativeRenderer& GetGlobalRenderer() noexcept;

}  // namespace peggle2::native_renderer::detail
