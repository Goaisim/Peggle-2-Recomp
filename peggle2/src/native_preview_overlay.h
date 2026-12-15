#pragma once

#include <rex/platform.h>

#if !REX_PLATFORM_IOS

#include <cstdint>
#include <memory>
#include <vector>

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/ui/flags.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/presenter.h>
#include <rex/ui/window.h>

#include "native_renderer.h"

namespace peggle2::native_renderer {

// Full-screen background overlay presenting Native SDL_GPU rendered frames into the active
// ReXGlue Presenter swapchain while keeping ImGui overlays, toasts, and live F5 Xenos toggle intact.
class NativePreviewOverlay final : public rex::ui::ImGuiDialog {
 public:
  NativePreviewOverlay(rex::ui::ImGuiDrawer* imgui_drawer,
                       rex::ui::ImmediateDrawer* immediate_drawer,
                       rex::ui::Window* window)
      : ImGuiDialog(imgui_drawer), immediate_drawer_(immediate_drawer), window_(window) {}

  ~NativePreviewOverlay() override { frame_tex_.reset(); }

  void SetTexFilterPoint(bool point) noexcept { use_point_ = point; }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (window_) {
      SetWindowPhysicalSize(window_->GetActualPhysicalWidth(), window_->GetActualPhysicalHeight());
    }

    const bool native_active = IsNativeRendererActive();
    const auto nt = rex::ui::Presenter::GetNativeRendererTelemetry();
    if (!native_active || !nt.bypass_effective) {
      return;
    }

    uint32_t w = 0;
    uint32_t h = 0;
    if (immediate_drawer_ != nullptr &&
        CopyLatestFrameRgba8(last_seq_, w, h, rgba_buf_) &&
        w > 0 && h > 0) {
      const auto filter = use_point_ ? rex::ui::ImmediateTextureFilter::kNearest
                                     : rex::ui::ImmediateTextureFilter::kLinear;
      if (!frame_tex_ || frame_tex_->width != w || frame_tex_->height != h ||
          tex_point_ != use_point_) {
        frame_tex_ = immediate_drawer_->CreateTexture(w, h, filter, false, rgba_buf_.data());
        tex_point_ = use_point_;
      } else if (!immediate_drawer_->UpdateTexture(frame_tex_.get(), rgba_buf_.data())) {
        frame_tex_.reset();
      }
    }

    if (frame_tex_ && frame_tex_->width > 0 && frame_tex_->height > 0) {
      ImDrawList* bg = ImGui::GetBackgroundDrawList();
      const ImVec2 disp = io.DisplaySize;
      bg->AddRectFilled(ImVec2(0.0f, 0.0f), disp, IM_COL32(0, 0, 0, 255));
      float x0 = 0.0f, y0 = 0.0f, x1 = disp.x, y1 = disp.y;
      if (REXCVAR_GET(present_letterbox) && disp.x > 0.0f && disp.y > 0.0f) {
        constexpr float kAspect = 16.0f / 9.0f;
        const float cur_aspect = disp.x / disp.y;
        if (cur_aspect > kAspect + 0.001f) {
          const float draw_w = disp.y * kAspect;
          x0 = 0.5f * (disp.x - draw_w);
          x1 = x0 + draw_w;
        } else if (cur_aspect < kAspect - 0.001f) {
          const float draw_h = disp.x / kAspect;
          y0 = 0.5f * (disp.y - draw_h);
          y1 = y0 + draw_h;
        }
      }
      bg->AddImage(reinterpret_cast<ImTextureID>(frame_tex_.get()), ImVec2(x0, y0), ImVec2(x1, y1));
    }
  }

 private:
  rex::ui::ImmediateDrawer* immediate_drawer_ = nullptr;
  rex::ui::Window* window_ = nullptr;
  std::unique_ptr<rex::ui::ImmediateTexture> frame_tex_;
  std::vector<uint8_t> rgba_buf_;
  uint64_t last_seq_ = 0;
  bool use_point_ = false;
  bool tex_point_ = false;
};

}  // namespace peggle2::native_renderer

#endif
