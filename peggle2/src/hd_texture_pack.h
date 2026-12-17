// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from ChanseyIsTheBest/peggle2-nx (GPL-3.0) for Peggle-2-Recomp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <rex/graphics/host_texture_override.h>
#include <rex/platform.h>

namespace peggle2::hd {

struct PackEntry {
  uint64_t key = 0;         // XXH3-64 of guest linear BC3 bytes
  uint64_t offset = 0;      // Offset of compressed chunk table inside peggle2_hd.pack
  uint64_t hash = 0;        // XXH3-64 of decompressed HD BC3 image
  uint32_t raw_bytes = 0;
  uint32_t chunks = 0;
  uint16_t guest_width = 0;
  uint16_t guest_height = 0;
  uint16_t hd_width = 0;
  uint16_t hd_height = 0;
};
static_assert(sizeof(PackEntry) == 40);

enum class LookupStatus : uint8_t {
  kMiss = 0,
  kPending = 1,
  kReady = 2,
};

/// Decoded 1080p HD texture payload kept completely independent of Xenos / GPU APIs
/// so Vulkan, D3D12, Metal, and future native 2D renderers can consume it directly.
struct DecodedTexture {
  uint64_t key = 0;
  uint64_t hash = 0;
  uint32_t guest_width = 0;
  uint32_t guest_height = 0;
  uint32_t hd_width = 0;
  uint32_t hd_height = 0;
  uint32_t raw_bytes = 0;
  std::vector<uint8_t> data;  // Tightly-packed BC3 blocks (raw_bytes)
#if REX_PLATFORM_IOS
  std::vector<uint8_t> rgba;
  size_t CacheBytes() const { return data.size() + rgba.size(); }
#else
  size_t CacheBytes() const { return data.size(); }
#endif
};

/// Thread-safe, non-blocking async streaming provider for peggle2_hd.pack.
class HdTexturePack final : public rex::graphics::HostTextureOverrideProvider {
 public:
  HdTexturePack();
  ~HdTexturePack() override;

  /// Configures candidate root directories (searched for hd_textures/peggle2_hd.pack
  /// and peggle2_hd.pack).
  void SetSearchPaths(std::vector<std::filesystem::path> roots);

  /// Scans configured roots for peggle2_hd.pack / peggle2_hd.idx, maps the pack into
  /// read-only virtual memory, and starts background decode workers + UI pre-warm.
  bool EnsureLoaded();

  /// Joins background worker threads cleanly and releases mapped file + LRU memory.
  /// Safe to call multiple times (called on app shutdown/close as well as destructor).
  void Shutdown();

  /// Controls whether HD overrides are active (toggled live via F1 Settings).
  void SetEnabled(bool enabled);
  void PausePrewarm(bool paused);
  bool IsEnabled() const override;

  /// True if a valid HD texture pack has been discovered and memory-mapped.
  bool IsAvailable() const;

  size_t GetAtlasCount() const;
  uint64_t GetTotalRawBytes() const;
  std::string GetPackPath() const;
  size_t GetCacheUsedBytes() const;
  size_t GetCacheBudgetBytes() const;
  size_t GetWorkerCount() const;

  /// Decoupled native-renderer-ready non-blocking query:
  /// - kReady: tex_out receives pinned shared_ptr to tightly-packed BC3 pixels (0 ms stall).
  /// - kPending: pack matched; background worker is decoding it, tex_out stays empty.
  /// - kMiss: rejected by O(1) (w, h, format) pre-filter or hash not in pack.
  LookupStatus AcquireDecoded(uint32_t guest_width, uint32_t guest_height,
                              uint32_t row_pitch_bytes, uint32_t format,
                              const uint8_t* guest_data, size_t guest_data_bytes,
                              std::shared_ptr<const DecodedTexture>& tex_out,
                              rex::graphics::HostTextureOverrideInfo* info_out = nullptr);

  /// Zero-hash non-blocking query by pack key for previously kPending textures or native caches.
  LookupStatus AcquireDecodedByKey(uint64_t pack_key, uint32_t guest_width, uint32_t guest_height,
                                   std::shared_ptr<const DecodedTexture>& tex_out,
                                   rex::graphics::HostTextureOverrideInfo* info_out = nullptr);

  uint64_t GetGeneration() const override;

  rex::graphics::HostTextureOverrideStatus Query(
      const rex::graphics::HostTextureOverrideRequest& request,
      rex::graphics::HostTextureOverrideInfo& info_out) override;

  rex::graphics::HostTextureOverrideStatus QueryKey(
      uint64_t pack_key, uint32_t width, uint32_t height,
      rex::graphics::HostTextureOverrideInfo& info_out) override;

  bool ReadData(const rex::graphics::HostTextureOverrideRequest& request,
                const rex::graphics::HostTextureOverrideInfo& info, uint8_t* dst_data,
                size_t dst_bytes) override;

  bool ReadDataByKey(uint64_t pack_key, uint32_t width, uint32_t height, uint8_t* dst_data,
                     size_t dst_bytes) override;

  /// Evicts decoded LRU entries to free RAM (keeping in-flight pins intact).
  void TrimScratchMemory();

  /// Deterministic test helpers (no impact on release runtime paths).
  void WaitForIdleForTests();
  void SetCacheBudgetBytesForTests(size_t bytes);

 private:
  bool OpenLocked();
  void CloseLocked(const char* reason);
  void StartWorkersLocked();
  void StopWorkersLocked();
  void EnqueuePrewarmLocked(const std::filesystem::path& pack_path);
  const PackEntry* FindEntryByKeyAndDims(uint64_t key, uint32_t width, uint32_t height) const;
  bool MatchesDimFormatFilter(uint32_t width, uint32_t height, uint32_t format) const;
  void WorkerLoop();
  bool DecodeEntryFromMappedPack(const PackEntry& entry, uint32_t chunk_bytes,
                                 const uint8_t* mapped_base, size_t mapped_size,
                                 std::shared_ptr<DecodedTexture>& out,
                                 const char*& error_reason_out) const;

  struct Impl;
  Impl* impl_ = nullptr;
};

HdTexturePack& GetHdTexturePack();

}  // namespace peggle2::hd
