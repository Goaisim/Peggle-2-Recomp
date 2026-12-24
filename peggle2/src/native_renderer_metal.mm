#include "native_renderer_internal.h"

#if REX_PLATFORM_IOS
#include "native_metal.h"
#include "native_renderer.h"
#include <rex/ui/presenter.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <chrono>
#include <memory>

namespace peggle2::native_renderer::detail {

// Same byte layout and UNORM color math as pass1_ui.hlsl. The presenter applies
// an identity ramp and writes opaque alpha only after guest blending.
static constexpr char kShaders[] = R"msl(
#include <metal_stdlib>
using namespace metal;
struct Vertex { packed_float4 pos; packed_float2 uv; packed_float4 col; };
struct VS { float4 viewport, scale, rows[6]; };
struct PS { float4 tint, flags; };
struct Varying { float4 pos [[position]]; float2 uv; float4 col; };
vertex Varying sprite(uint i [[vertex_id]], device const Vertex* v [[buffer(0)]],
                      constant VS& u [[buffer(1)]]) {
  float4 p = float4(v[i].pos);
  if (u.viewport.w > 0.5f) {
    p = float4(p.xy * u.viewport.xy + float2(-1, 1), saturate(p.z), 1);
  } else if (u.viewport.w < -0.5f) {
    p.w = 1;
    p = float4(dot(p,u.rows[0]), dot(p,u.rows[1]), dot(p,u.rows[2]), dot(p,u.rows[3]));
  } else if (p.w == 0) p.w = 1;
  return {p, float2(v[i].uv), float4(v[i].col) * u.scale};
}
fragment float4 shade(Varying v [[stage_in]], constant PS& u [[buffer(0)]],
                      texture2d<float> tex [[texture(0)]], sampler s [[sampler(0)]]) {
  float4 c = v.col * u.tint * mix(float4(1), tex.sample(s, v.uv), u.flags.x);
  if (c.a < u.flags.y) discard_fragment();
  return c;
}
fragment float4 movie(Varying v [[stage_in]], texture2d<float> y [[texture(0)]],
                      texture2d<float> cr [[texture(1)]], texture2d<float> cb [[texture(2)]],
                      texture2d<float> a [[texture(3)]], sampler s [[sampler(0)]]) {
  float luma = 1.1641f * (y.sample(s,v.uv).r - 16.f/255.f);
  float2 c = float2(cr.sample(s,v.uv).r, cb.sample(s,v.uv).r);
  c = all(c < 8.f/255.f) ? float2(0) : c - 128.f/255.f;
  return float4(saturate(luma + float3(1.5958f*c.x, -0.8135f*c.x - 0.3914f*c.y,
                                       2.0178f*c.y)), a.sample(s,v.uv).r);
}
)msl";

struct Texture {
  id<MTLTexture> image = nil;
  id<MTLTexture> cr = nil, cb = nil, alpha = nil;
};

struct Frame {
  id<MTLBuffer> vertices = nil, indices = nil;
  id<MTLCommandBuffer> submitted = nil;
  dispatch_semaphore_t ready = dispatch_semaphore_create(0);
  Texture output, depth, video;
};

struct MetalState {
  id<MTLCommandQueue> queue = nil;
  id<MTLFunction> vertex = nil, sprite = nil, movie = nil;
  id<MTLDepthStencilState> depth = nil;
  id<MTLSamplerState> samplers[4]{};
  std::unordered_map<uint64_t, id<MTLRenderPipelineState>> pipelines;
  Frame frames[3];
  Frame* current = nullptr;
  Texture white;
  bool failed = false;

  id<MTLTexture> Make(uint32_t w, uint32_t h, MTLPixelFormat format, MTLStorageMode storage) {
    auto* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                               width:w height:h mipmapped:NO];
    d.storageMode = storage;
    d.usage = storage == MTLStorageModeMemoryless ? MTLTextureUsageRenderTarget
            : storage == MTLStorageModeShared ? MTLTextureUsageShaderRead
            : MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    return [queue.device newTextureWithDescriptor:d];
  }

  bool Targets(Texture& color, Texture& z, uint32_t w, uint32_t h) {
    if (color.image.width == w && color.image.height == h && z.image) return true;
    color.image = Make(w, h, MTLPixelFormatRGBA8Unorm, MTLStorageModePrivate);
    z.image = Make(w, h, MTLPixelFormatDepth32Float_Stencil8, MTLStorageModeMemoryless);
    return color.image && z.image;
  }

  id<MTLRenderPipelineState> Pipeline(uint32_t control, uint32_t mask, bool video) {
    const uint64_t key = uint64_t(video) << 40 | uint64_t(mask) << 32 | control;
    if (auto it = pipelines.find(key); it != pipelines.end()) return it->second;
    if (pipelines.size() >= 128) return nil;
    auto* p = [MTLRenderPipelineDescriptor new];
    p.vertexFunction = vertex;
    p.fragmentFunction = video ? movie : sprite;
    p.depthAttachmentPixelFormat = p.stencilAttachmentPixelFormat = MTLPixelFormatDepth32Float_Stencil8;
    auto* color = p.colorAttachments[0];
    color.pixelFormat = MTLPixelFormatRGBA8Unorm;
    color.writeMask = MTLColorWriteMask(((mask & 1) << 3) | ((mask & 2) << 1) |
                                        ((mask & 4) >> 1) | ((mask & 8) >> 3));
    if (control) {
      constexpr MTLBlendFactor factors[] = {
          MTLBlendFactorZero, MTLBlendFactorOne, MTLBlendFactorZero, MTLBlendFactorZero,
          MTLBlendFactorSourceColor, MTLBlendFactorOneMinusSourceColor,
          MTLBlendFactorSourceAlpha, MTLBlendFactorOneMinusSourceAlpha,
          MTLBlendFactorDestinationColor, MTLBlendFactorOneMinusDestinationColor,
          MTLBlendFactorDestinationAlpha, MTLBlendFactorOneMinusDestinationAlpha};
      constexpr MTLBlendOperation ops[] = {MTLBlendOperationAdd, MTLBlendOperationSubtract,
          MTLBlendOperationMin, MTLBlendOperationMax, MTLBlendOperationReverseSubtract};
      auto factor = [&](uint32_t f, bool alpha) {
        f &= 31;
        if (alpha && (f == 4 || f == 5 || f == 8 || f == 9)) f += 2;
        return f < 12 ? factors[f] : MTLBlendFactorOne;
      };
      const uint32_t alpha = control & (1u << 29) ? control >> 16 : control;
      color.blendingEnabled = YES;
      color.sourceRGBBlendFactor = factor(control, false);
      color.destinationRGBBlendFactor = factor(control >> 8, false);
      color.sourceAlphaBlendFactor = factor(alpha, true);
      color.destinationAlphaBlendFactor = factor(alpha >> 8, true);
      color.rgbBlendOperation = ops[((control >> 5) & 7) < 5 ? (control >> 5) & 7 : 0];
      color.alphaBlendOperation = ops[((alpha >> 5) & 7) < 5 ? (alpha >> 5) & 7 : 0];
    }
    NSError* error = nil;
    id<MTLRenderPipelineState> result = [queue.device newRenderPipelineStateWithDescriptor:p error:&error];
    if (result) pipelines.emplace(key, result);
    else NSLog(@"Native Metal pipeline: %@", error);
    return result;
  }
};

bool NativeRenderer::Initialize(bool) {
  if (device_) return true;
  @autoreleasepool {
    auto state = std::make_unique<MetalState>();
    state->queue = PeggleNativeQueue();
    id<MTLDevice> gpu = state->queue.device;
    if (!gpu) return false;
    NSError* error = nil;
    id<MTLLibrary> lib = [gpu newLibraryWithSource:@(kShaders) options:nil error:&error];
    if (!lib) {
      NSLog(@"Native Metal shader: %@", error);
      return false;
    }
    state->vertex = [lib newFunctionWithName:@"sprite"];
    state->sprite = [lib newFunctionWithName:@"shade"];
    state->movie = [lib newFunctionWithName:@"movie"];
    state->depth = [gpu newDepthStencilStateWithDescriptor:[MTLDepthStencilDescriptor new]];
    if (!state->depth || !state->Pipeline(0, 15, false) || !state->Pipeline(0, 15, true)) return false;
    for (unsigned i = 0; i < 4; ++i) {
      auto* s = [MTLSamplerDescriptor new];
      s.minFilter = s.magFilter = (i & 1) ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
      s.sAddressMode = s.tAddressMode = (i & 2) ? MTLSamplerAddressModeClampToEdge : MTLSamplerAddressModeRepeat;
      state->samplers[i] = [gpu newSamplerStateWithDescriptor:s];
      if (!state->samplers[i]) return false;
    }
    for (auto& frame : state->frames) {
      frame.vertices = [gpu newBufferWithLength:kVertexBufferCapacity options:MTLResourceStorageModeShared];
      frame.indices = [gpu newBufferWithLength:kIndexBufferCapacity options:MTLResourceStorageModeShared];
      if (!frame.vertices || !frame.indices) return false;
    }
    state->white.image = state->Make(1, 1, MTLPixelFormatRGBA8Unorm, MTLStorageModeShared);
    if (!state->white.image) return false;
    const uint32_t white = 0xffffffff;
    [state->white.image replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 withBytes:&white bytesPerRow:4];
    white_texture_ = &state->white;
    device_ = state.release();
    return true;
  }
}

bool NativeRenderer::PrepareTargets(uint32_t width, uint32_t height) {
  @autoreleasepool {
    // Never overwrite geometry or movie planes still being read by Metal.
    Frame* available = nullptr;
    for (unsigned i = 0; i < 3; ++i) {
      auto& slot = device_->frames[(frame_counter_ + i) % 3];
      if (!slot.submitted || dispatch_semaphore_wait(slot.ready, DISPATCH_TIME_NOW) == 0) {
        available = &slot;
        break;
      }
    }
    device_->current = available;
    if (!available) return false;
    auto& f = *available;
    staging_vb_.bytes = static_cast<uint8_t*>(f.vertices.contents);
    staging_ib_.bytes = static_cast<uint8_t*>(f.indices.contents);
    device_->failed = f.submitted.status == MTLCommandBufferStatusError ||
                      !device_->Targets(f.output, f.depth, width, height);
    f.submitted = nil;
    rex::ui::Presenter::SetBypassXenosPm4(!device_->failed);
    target_width_ = width;
    target_height_ = height;
    return true;
  }
}

bool NativeRenderer::PrepareAux(ResolvedSurfaceTarget& rt, uint32_t w, uint32_t h) {
  @autoreleasepool {
    if (rt.color_tex && rt.width == w && rt.height == h) return true;
    if (rt.color_tex) pending_release_textures_.push_back(rt.color_tex);
    if (rt.depth_tex) pending_release_textures_.push_back(rt.depth_tex);
    rt.color_tex = new Texture;
    rt.depth_tex = new Texture;
    if (!device_->Targets(*rt.color_tex, *rt.depth_tex, w, h)) {
      rt.width = rt.height = 0;
      device_->failed = true;
      return false;
    }
    rt.width = w;
    rt.height = h;
    return true;
  }
}

bool NativeRenderer::SupportsBC() const {
  if (@available(iOS 16.4, *)) return device_->queue.device.supportsBCTextureCompression;
  return false;
}

Texture* NativeRenderer::UploadBC(const uint8_t* blocks, uint32_t w, uint32_t h, bool bc1) {
  if (@available(iOS 16.4, *)) {
    @autoreleasepool {
      auto format = bc1 ? MTLPixelFormatBC1_RGBA : MTLPixelFormatBC3_RGBA;
      id<MTLTexture> image = device_->Make(w, h, format, MTLStorageModeShared);
      if (!image) return nullptr;
      [image replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0
                 withBytes:blocks bytesPerRow:(w / 4) * (bc1 ? 8 : 16)];
      return new Texture{image};
    }
  }
  return nullptr;
}

Texture* NativeRenderer::UploadTexture(uint32_t w, uint32_t h, const std::vector<uint8_t>& pixels) {
  @autoreleasepool {
    if (pixels.size() < size_t(w) * h * 4) return nullptr;
    id<MTLTexture> image = device_->Make(w, h, MTLPixelFormatRGBA8Unorm, MTLStorageModeShared);
    if (!image) return nullptr;
    [image replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0
              withBytes:pixels.data() bytesPerRow:w*4];
    return new Texture{image};
  }
}

Texture* NativeRenderer::UploadVideo(uint32_t w, uint32_t h, bool alpha) {
  @autoreleasepool {
    auto& video = device_->current->video;
    auto plane = [&](id<MTLTexture> image, const auto& bytes, unsigned width, unsigned height) {
      if (image.width != width || image.height != height)
        image = device_->Make(width, height, MTLPixelFormatR8Unorm, MTLStorageModeShared);
      [image replaceRegion:MTLRegionMake2D(0,0,width,height) mipmapLevel:0
                 withBytes:bytes.data() bytesPerRow:width];
      return image;
    };
    video.image = plane(video.image, bink_y_, w, h);
    video.cr = plane(video.cr, bink_cr_, w/2, h/2);
    video.cb = plane(video.cb, bink_cb_, w/2, h/2);
    video.alpha = alpha ? plane(video.alpha, bink_a_, w, h) : white_texture_->image;
    return video.image && video.cr && video.cb && video.alpha ? &video : nullptr;
  }
}

void NativeRenderer::EndFrameAndPresent() {
  @autoreleasepool {
    if (!frame_open_) return;
    const auto start = std::chrono::steady_clock::now();
    frame_open_ = false;
    auto& state = *device_;
    auto& f = *state.current;
    const bool present = present_main_;
    // Auxiliary resolves may feed a later frame even when this present is skipped.
    if (!state.failed && (present || resolved_job_count_)) {
      id<MTLCommandBuffer> cmd = [state.queue commandBuffer];

      auto encode = [&](Texture& color, Texture& depth, const float* clear,
                        const std::vector<QueuedDraw>& draws) {
        auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        auto* target = pass.colorAttachments[0];
        target.texture = color.image;
        target.loadAction = clear ? MTLLoadActionClear : MTLLoadActionLoad;
        if (clear) target.clearColor = MTLClearColorMake(clear[0], clear[1], clear[2], clear[3]);
        // Resolved color is sampled later. Only depth and stencil are transient.
        target.storeAction = MTLStoreActionStore;
        pass.depthAttachment.texture = pass.stencilAttachment.texture = depth.image;
        pass.depthAttachment.loadAction = pass.stencilAttachment.loadAction = MTLLoadActionDontCare;
        pass.depthAttachment.storeAction = pass.stencilAttachment.storeAction = MTLStoreActionDontCare;
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
        if (!enc) return false;
        [enc setDepthStencilState:state.depth];
        const int w = int(color.image.width), h = int(color.image.height);
      id<MTLRenderPipelineState> bound = nil;
      const QueuedDraw* previous = nullptr;
        for (const auto& d : draws) {
          const auto& sc = d.scissor;
          int sw = std::min(w - sc.x, sc.w), sh = std::min(h - sc.y, sc.h);
          const auto& v = d.viewport;
          if (sw <= 0 || sh <= 0 || v.x >= w || v.y >= h) continue;
          auto& tex = *d.albedo_tex;
          const bool movie = tex.cr != nil;
          auto pipe = state.Pipeline(d.guest_blend_control, d.guest_color_mask & 15, movie);
          if (!pipe || !tex.image || tex.image == color.image) {
            [enc endEncoding];
            return false;
          }
          if (bound != pipe) {
            [enc setRenderPipelineState:pipe];
            bound = pipe;
          }
          [enc setViewport:MTLViewport{v.x, v.y, std::min(v.w, float(w)-v.x),
                                       std::min(v.h, float(h)-v.y), v.min_depth, v.max_depth}];
          [enc setScissorRect:MTLScissorRect{NSUInteger(sc.x), NSUInteger(sc.y),
                                             NSUInteger(sw), NSUInteger(sh)}];
          [enc setVertexBuffer:f.vertices offset:d.vb_offset atIndex:0];
          [enc setVertexBytes:staging_consts_.data()+d.vs_const_offset length:sizeof(Pass1VSConst) atIndex:1];
        if (!previous || previous->albedo_tex != d.albedo_tex)
          [enc setFragmentTexture:tex.image atIndex:0];
        if (!previous || previous->clamp_uv != d.clamp_uv ||
            previous->force_point_sampler != d.force_point_sampler)
          [enc setFragmentSamplerState:state.samplers[2*d.clamp_uv + d.force_point_sampler] atIndex:0];
        previous = &d;
          if (movie) {
            [enc setFragmentTexture:tex.cr atIndex:1];
            [enc setFragmentTexture:tex.cb atIndex:2];
            [enc setFragmentTexture:tex.alpha atIndex:3];
          } else {
            [enc setFragmentBytes:staging_consts_.data()+d.ps_const_offset length:sizeof(Pass1PSConst) atIndex:0];
          }
          if (d.indexed) {
            [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:d.index_count
                             indexType:(d.indices_32bit ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16)
                           indexBuffer:f.indices indexBufferOffset:d.ib_offset];
          } else {
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:d.vertex_count];
          }
        }
        [enc endEncoding];
        return true;
      };
      for (size_t i = 0; i < resolved_job_count_ && !state.failed; ++i) {
        auto& job = resolved_surface_jobs_[i];
        auto& rt = resolved_surfaces_.at(job.phys_base);
        state.failed = !encode(*rt.color_tex, *rt.depth_tex,
                               job.has_clear ? job.clear_color : nullptr, job.draws);
      }
      if (present && !state.failed)
        state.failed = !encode(f.output, f.depth, clear_color_, queued_draws_);
      if (!state.failed) {
        dispatch_semaphore_t ready = f.ready;
        [cmd addCompletedHandler:^(id<MTLCommandBuffer>) {
          dispatch_semaphore_signal(ready);
        }];
        f.submitted = cmd;
        PeggleCommitNative(cmd, present ? f.output.image : nil, uint32_t(queued_draws_.size()));
        if (present) rex::ui::Presenter::SetBypassXenosPm4(true);
      }
    }
    if (state.failed) rex::ui::Presenter::SetBypassXenosPm4(false);
    frame_cpu_ns_ += std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - start).count();
    PublishTelemetry(true, true, rex::ui::Presenter::IsBypassXenosPm4(),
                     state.failed ? "Metal submission failed" : "");

    // Metal retains encoded resources until completion. Evict only after encoding.
    constexpr size_t budget = 192u << 20;
    size_t bytes = 0;
    for (const auto& [key, entry] : tex_cache_)
      if (entry.texture) bytes += entry.texture->image.allocatedSize;
    while (bytes > budget || tex_cache_.size() > 2048) {
      auto oldest = std::min_element(tex_cache_.begin(), tex_cache_.end(),
          [](const auto& a, const auto& b) {
            return a.second.last_used_frame < b.second.last_used_frame;
          });
      if (auto* tex = oldest->second.texture) {
        bytes -= tex->image.allocatedSize;
        delete tex;
      }
      tex_cache_.erase(oldest);
    }
    assert(bytes <= budget);
    FlushPendingTextureReleases();
  }
}

void NativeRenderer::FlushPendingTextureReleases() {
  for (auto* tex : pending_release_textures_) delete tex;
  pending_release_textures_.clear();
}

void NativeRenderer::PublishTelemetry(bool active, bool requested, bool effective,
                                      const char* reason) const {
  rex::ui::NativeRendererTelemetry stats{};
  stats.active = active;
  stats.direct_bypass_xenos = requested;
  stats.bypass_effective = effective;
  stats.device_ready = is_ready();
  stats.total_draws = stats.pass1_ui_draws = frame_pass1_draws_;
  stats.native_cpu_ms = float(frame_cpu_ns_) * 1e-6f;
  stats.output_width = target_width_;
  stats.output_height = target_height_;
  std::snprintf(stats.driver_name, sizeof(stats.driver_name), "Metal");
  std::snprintf(stats.bypass_fallback_reason, sizeof(stats.bypass_fallback_reason), "%s", reason);
  rex::ui::Presenter::SetNativeRendererTelemetry(stats);
  if (reason[0]) SetRendererMode(kRendererXenos);
}

void NativeRenderer::Shutdown() {
  rex::ui::Presenter::SetBypassXenosPm4(false);
  ClearTextureCache();
  FlushPendingTextureReleases();
  for (auto& [base, rt] : resolved_surfaces_) {
    delete rt.color_tex;
    delete rt.depth_tex;
  }
  resolved_surfaces_.clear();
  delete device_;
  device_ = nullptr;
  bink_tex_ = white_texture_ = nullptr;
  frame_open_ = false;
}

}  // namespace peggle2::native_renderer::detail
#endif
