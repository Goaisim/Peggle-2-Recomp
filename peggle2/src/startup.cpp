#include "startup.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ui/immediate_drawer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#define PL_MPEG_IMPLEMENTATION
#include "../thirdparty/pl_mpeg.h"

namespace peggle2 {
namespace {
bool AudioMuted() { return rex::cvar::GetFlagByName("audio_mute") == "true"; }

class Startup final : public rex::ui::ImGuiDialog {
 public:
  Startup(rex::ui::ImGuiDrawer* gui, rex::ui::ImmediateDrawer* drawer,
          plm_t* movie, std::function<void()> done)
      : ImGuiDialog(gui),
        drawer_(drawer),
        movie_(movie),
        done_(std::move(done)) {
    pixels_.resize(plm_get_width(movie) * plm_get_height(movie) * 4, 255);
    plm_set_video_decode_callback(
        movie,
        [](plm_t*, plm_frame_t* frame, void* context) {
          auto& self = *static_cast<Startup*>(context);
          if (frame->width * frame->height * 4 != self.pixels_.size()) {
            self.failed_ = true;
            return;
          }
          plm_frame_to_rgba(frame, self.pixels_.data(), frame->width * 4);
          self.dirty_ = true;
        },
        this);
    pads_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (pads_) {
      int count = 0;
      auto ids = SDL_GetGamepads(&count);
      if (count) pad_ = SDL_OpenGamepad(ids[0]);
      SDL_free(ids);
    }
    audio_ = !AudioMuted() && SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, plm_get_samplerate(movie)};
    if (audio_ && spec.freq > 0)
      stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                          &spec, nullptr, nullptr);
    if (stream_ && SDL_ResumeAudioStreamDevice(stream_)) {
      plm_set_audio_lead_time(movie, 0.08);
      plm_set_audio_decode_callback(
          movie,
          [](plm_t*, plm_samples_t* samples, void* context) {
            SDL_PutAudioStreamData(static_cast<Startup*>(context)->stream_,
                                   samples->interleaved,
                                   samples->count * 2 * sizeof(float));
          },
          this);
    } else
      plm_set_audio_enabled(movie, 0);
  }
  ~Startup() override {
    if (stream_) SDL_DestroyAudioStream(stream_);
    if (audio_) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (pad_) SDL_CloseGamepad(pad_);
    if (pads_) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    plm_destroy(movie_);
  }
  void OnDraw(ImGuiIO& io) override {
    if (!done_) return;
    const auto now = SDL_GetTicks();
    if (!start_) {
      start_ = now;
      REXLOG_INFO(
          "[Startup] {} fps, audio {} Hz", plm_get_framerate(movie_),
          plm_get_audio_enabled(movie_) ? plm_get_samplerate(movie_) : 0);
    }
    if (pad_) SDL_UpdateGamepads();
    if (failed_ || now - start_ > 12000 || plm_has_ended(movie_) ||
        ImGui::IsMouseClicked(0) || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
        ImGui::IsKeyPressed(ImGuiKey_Enter) ||
        ImGui::IsKeyPressed(ImGuiKey_Space) ||
        ImGui::IsKeyPressed(ImGuiKey_A) ||
        (pad_ && (SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_SOUTH) ||
                  SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_START)))) {
      if (stream_) {
        SDL_PauseAudioStreamDevice(stream_);
        SDL_ClearAudioStream(stream_);
      }
      REXLOG_INFO("[Startup] {} after {} ms, {} frames presented",
                  failed_                 ? "failed"
                  : plm_has_ended(movie_) ? "ended"
                                          : "interrupted",
                  now - start_, presented_);
      auto finish = std::move(done_);
      finish();
      return;
    }
    plm_decode(movie_, std::clamp((now - start_) * 0.001 +
                                      0.5 / plm_get_framerate(movie_) -
                                      plm_get_time(movie_),
                                  0., 0.1));
    if (dirty_) {
      ++presented_;
      dirty_ = false;
      if (!texture_)
        texture_ = drawer_->CreateTexture(
            plm_get_width(movie_), plm_get_height(movie_),
            rex::ui::ImmediateTextureFilter::kLinear, false, pixels_.data());
      else if (!drawer_->UpdateTexture(texture_.get(), pixels_.data()))
        failed_ = true;
      if (!texture_) failed_ = true;
    }
    auto* draw = ImGui::GetForegroundDrawList();
    auto size = io.DisplaySize;
    float u = std::min(size.x / 16, size.y / 9) * 0.5f;
    draw->AddRectFilled({0, 0}, size, IM_COL32_BLACK);
    if (texture_)
      draw->AddImage(reinterpret_cast<ImTextureID>(texture_.get()),
                     {size.x / 2 - 16 * u, size.y / 2 - 9 * u},
                     {size.x / 2 + 16 * u, size.y / 2 + 9 * u});
  }

 private:
  rex::ui::ImmediateDrawer* drawer_;
  plm_t* movie_;
  std::function<void()> done_;
  std::vector<uint8_t> pixels_;
  std::unique_ptr<rex::ui::ImmediateTexture> texture_;
  SDL_AudioStream* stream_ = nullptr;
  SDL_Gamepad* pad_ = nullptr;
  unsigned presented_ = 0;
  Uint64 start_ = 0;
  bool dirty_ = false, failed_ = false, audio_ = false, pads_ = false;
};
}  // namespace
std::unique_ptr<rex::ui::ImGuiDialog> StartMovie(
    rex::ui::ImGuiDrawer* gui, rex::ui::ImmediateDrawer* drawer,
    const std::filesystem::path& path, std::function<void()> done) {
  if (!gui || !drawer) return {};
  auto* movie = plm_create_with_filename(path.string().c_str());
  if (!movie) {
    REXLOG_WARN("[Startup] Cannot open {}, continuing boot", path.string());
    return {};
  }
  if (plm_get_width(movie) != 1280 || plm_get_height(movie) != 720) {
    plm_destroy(movie);
    return {};
  }
  return std::make_unique<Startup>(gui, drawer, movie, std::move(done));
}
}  // namespace peggle2

void PlayGuideSound(const char* name) {
  struct Output {
    bool ready = SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioStream* stream = nullptr;
    ~Output() {
      if (stream) SDL_DestroyAudioStream(stream);
      if (ready) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
  };
  static Output output;
  if (!output.ready) return;
  SDL_AudioSpec spec{};
  Uint8* data = nullptr;
  Uint32 length = 0;
  auto path = rex::filesystem::GetExecutableFolder() / "guide" /
              (std::string(name) + ".wav");
  if (!SDL_LoadWAV(path.string().c_str(), &spec, &data, &length)) {
    REXLOG_WARN("[Guide] Cannot load {}", path.string());
    return;
  }
  if (!output.stream)
    output.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                              &spec, nullptr, nullptr);
  if (output.stream) {
    SDL_ClearAudioStream(output.stream);
    SDL_SetAudioStreamFormat(output.stream, &spec, nullptr);
    SDL_SetAudioStreamGain(output.stream, 0.55f);
    if (!SDL_PutAudioStreamData(output.stream, data, length) ||
        !SDL_ResumeAudioStreamDevice(output.stream))
      REXLOG_WARN("[Guide] {} playback failed: {}", name, SDL_GetError());
    else {
      static bool logged = false;
      if (!logged) REXLOG_INFO("[Guide] Audio stream started with {}", name);
      logged = true;
    }
  }
  SDL_free(data);
}
