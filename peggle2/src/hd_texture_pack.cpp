// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from ChanseyIsTheBest/peggle2-nx (GPL-3.0) for Peggle-2-Recomp.
#include "hd_texture_pack.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <rex/filesystem.h>
#include <rex/hash.h>
#include <rex/logging.h>
#include <rex/platform.h>

#if REX_PLATFORM_WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#if REX_PLATFORM_IOS
#include <pthread/qos.h>
#include "native_renderer.h"
#endif
#endif
#include "background_qos.h"

namespace peggle2::hd {
namespace {

constexpr uint32_t kMagic = 0x44483250u;  // 'P2HD'
constexpr uint32_t kVersion = 1;
// Value of xenos::TextureFormat::k_DXT4_5; stored numerically so this unit stays decoupled from Xenos.
constexpr uint32_t kDefaultBc3Format = 20u;
constexpr size_t kMaxPendingDemandQueue = 256;
constexpr size_t kRecentPinSlots = 16;

struct FormatDimKey {
  uint16_t width = 0;
  uint16_t height = 0;
  uint32_t format = kDefaultBc3Format;

  bool operator<(const FormatDimKey& o) const {
    if (width != o.width) return width < o.width;
    if (height != o.height) return height < o.height;
    return format < o.format;
  }
  bool operator==(const FormatDimKey& o) const {
    return width == o.width && height == o.height && format == o.format;
  }
};

struct LruKey {
  uint64_t key = 0;
  uint32_t width = 0;
  uint32_t height = 0;

  bool operator==(const LruKey& o) const {
    return key == o.key && width == o.width && height == o.height;
  }
};

struct LruKeyHasher {
  size_t operator()(const LruKey& k) const {
    uint64_t h = k.key ^ (uint64_t(k.width) << 40) ^ (uint64_t(k.height) << 20);
    return static_cast<size_t>(h ^ (h >> 33));
  }
};

struct QueueJob {
  LruKey lru_key;
  PackEntry entry{};
};

uint64_t QuerySystemRamBytes() {
#if REX_PLATFORM_WIN32
  MEMORYSTATUSEX ms{};
  ms.dwLength = sizeof(ms);
  if (GlobalMemoryStatusEx(&ms)) {
    return static_cast<uint64_t>(ms.ullTotalPhys);
  }
#elif defined(__APPLE__)
  uint64_t memsize = 0;
  size_t len = sizeof(memsize);
  if (sysctlbyname("hw.memsize", &memsize, &len, nullptr, 0) == 0 && memsize > 0) {
    return memsize;
  }
#else
  long pages = sysconf(_SC_PHYS_PAGES);
  long page_size = sysconf(_SC_PAGESIZE);
  if (pages > 0 && page_size > 0) {
    return static_cast<uint64_t>(pages) * static_cast<uint64_t>(page_size);
  }
#endif
  return 8ULL << 30;
}

size_t ComputeDefaultCacheBudgetBytes(uint64_t total_ram_bytes) {
#if REX_PLATFORM_IOS
  (void)total_ram_bytes;
  return 128ULL << 20;
#else
  if (total_ram_bytes <= (4ULL << 30)) {
    return 128ULL << 20;
  }
  if (total_ram_bytes < (12ULL << 30)) {
    return 192ULL << 20;
  }
  return 512ULL << 20;
#endif
}

size_t ComputeWorkerThreadCount(uint64_t total_ram_bytes) {
  const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
#if REX_PLATFORM_IOS
  (void)total_ram_bytes;
  return hw >= 4 ? 2u : 1u;
#else
  if (total_ram_bytes <= (4ULL << 30) || hw <= 4) {
    return 2u;
  }
  return std::clamp<size_t>(hw / 2, 2u, 4u);
#endif
}

bool ParseP2hdHeaderAndEntries(const uint8_t* data, size_t data_size, uint32_t& chunk_bytes_out,
                               std::vector<PackEntry>& entries_out, uint64_t& total_raw_out) {
  if (!data || data_size < 16) {
    return false;
  }
  uint32_t header[4] = {};
  std::memcpy(header, data, sizeof(header));
  if (header[0] != kMagic || header[1] != kVersion || header[2] == 0 || header[2] > 65536 ||
      header[3] < 4096 || header[3] > (16u << 20)) {
    return false;
  }
  const size_t table_bytes = static_cast<size_t>(header[2]) * sizeof(PackEntry);
  if (data_size < 16 + table_bytes) {
    return false;
  }
  chunk_bytes_out = header[3];
  entries_out.resize(header[2]);
  std::memcpy(entries_out.data(), data + 16, table_bytes);

  total_raw_out = 0;
  for (const PackEntry& e : entries_out) {
    if ((e.hd_width & 3u) != 0 || (e.hd_height & 3u) != 0 || e.chunks == 0 ||
        e.raw_bytes != uint32_t(e.hd_width / 4) * (e.hd_height / 4) * 16u ||
        e.chunks != (e.raw_bytes + chunk_bytes_out - 1u) / chunk_bytes_out) {
      entries_out.clear();
      return false;
    }
    total_raw_out += e.raw_bytes;
  }
  return true;
}

bool ValidatePackOffsets(const std::vector<PackEntry>& entries, size_t pack_size) {
  for (const PackEntry& e : entries) {
    const uint64_t table_bytes = uint64_t(e.chunks) * sizeof(uint32_t);
    if (e.offset < 16 || e.offset > pack_size || table_bytes > pack_size - e.offset) {
      return false;
    }
  }
  return true;
}

bool ReadFileToBytes(const std::filesystem::path& path, size_t max_bytes, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f.is_open()) return false;
  const std::streamoff sz = f.tellg();
  if (sz <= 0 || static_cast<size_t>(sz) > max_bytes) return false;
  f.seekg(0, std::ios::beg);
  out.resize(static_cast<size_t>(sz));
  if (!f.read(reinterpret_cast<char*>(out.data()), sz)) {
    out.clear();
    return false;
  }
  return true;
}

// Bounds-checked LZ4 block decoder returning decompressed byte count or -1 on error.
int64_t Lz4DecompressBlock(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size) {
  const uint8_t* ip = in;
  const uint8_t* const iend = in + in_size;
  uint8_t* op = out;
  uint8_t* const oend = out + out_size;
  while (ip < iend) {
    const uint32_t token = *ip++;
    size_t literals = token >> 4;
    if (literals == 15) {
      uint8_t b = 0;
      do {
        if (ip >= iend) return -1;
        b = *ip++;
        literals += b;
      } while (b == 255);
    }
    if (literals > static_cast<size_t>(iend - ip) || literals > static_cast<size_t>(oend - op)) {
      return -1;
    }
    std::memcpy(op, ip, literals);
    ip += literals;
    op += literals;
    if (ip >= iend) break;
    if (iend - ip < 2) return -1;
    const size_t offset = static_cast<size_t>(ip[0]) | (static_cast<size_t>(ip[1]) << 8);
    ip += 2;
    if (offset == 0 || offset > static_cast<size_t>(op - out)) return -1;
    size_t match = token & 15;
    if (match == 15) {
      uint8_t b = 0;
      do {
        if (ip >= iend) return -1;
        b = *ip++;
        match += b;
      } while (b == 255);
    }
    match += 4;
    if (match > static_cast<size_t>(oend - op)) return -1;
    const uint8_t* const from = op - offset;
    while (match > 0) {
      const size_t run = std::min(match, static_cast<size_t>(op - from));
      std::memcpy(op, from, run);
      op += run;
      match -= run;
    }
  }
  return static_cast<int64_t>(op - out);
}

uint64_t HashGuestLinearBc3(uint32_t width, uint32_t height, uint32_t row_pitch_bytes,
                            const uint8_t* guest_data, size_t guest_data_bytes) {
  if (!guest_data || width == 0 || height == 0) {
    return 0;
  }
  const uint32_t blocks_x = (width + 3u) / 4u;
  const uint32_t blocks_y = (height + 3u) / 4u;
  const uint32_t tight_row = blocks_x * 16u;
  if (row_pitch_bytes == 0 || row_pitch_bytes <= tight_row) {
    const size_t tight_bytes = static_cast<size_t>(tight_row) * blocks_y;
    if (guest_data_bytes < tight_bytes) {
      return 0;
    }
    return XXH3_64bits(guest_data, tight_bytes);
  }
  XXH3_state_t state;
  XXH3_64bits_reset(&state);
  for (uint32_t y = 0; y < blocks_y; ++y) {
    const size_t row_off = static_cast<size_t>(y) * row_pitch_bytes;
    if (row_off + tight_row > guest_data_bytes) {
      return 0;
    }
    XXH3_64bits_update(&state, guest_data + row_off, tight_row);
  }
  return XXH3_64bits_digest(&state);
}

bool ContainsAsciiCaseInsensitive(const std::string& hay, const char* needle) {
  const size_t nlen = std::strlen(needle);
  if (nlen == 0 || hay.size() < nlen) return false;
  for (size_t i = 0; i + nlen <= hay.size(); ++i) {
    bool ok = true;
    for (size_t j = 0; j < nlen; ++j) {
      if (std::toupper(static_cast<unsigned char>(hay[i + j])) !=
          std::toupper(static_cast<unsigned char>(needle[j]))) {
        ok = false;
        break;
      }
    }
    if (ok) return true;
  }
  return false;
}

class MappedPackFile {
 public:
  MappedPackFile() = default;
  ~MappedPackFile() { Close(); }
  MappedPackFile(const MappedPackFile&) = delete;
  MappedPackFile& operator=(const MappedPackFile&) = delete;

  bool Open(const std::filesystem::path& path) {
    Close();
#if REX_PLATFORM_WIN32
    file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) {
      return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(file_, &sz) || sz.QuadPart <= 0) {
      Close();
      return false;
    }
    mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!mapping_) {
      Close();
      return false;
    }
    void* ptr = MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0);
    if (!ptr) {
      Close();
      return false;
    }
    data_ = static_cast<const uint8_t*>(ptr);
    size_ = static_cast<size_t>(sz.QuadPart);
    return true;
#else
    fd_ = open(path.string().c_str(), O_RDONLY);
    if (fd_ < 0) {
      return false;
    }
    struct stat st{};
    if (fstat(fd_, &st) != 0 || st.st_size <= 0) {
      Close();
      return false;
    }
    void* ptr = mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_SHARED, fd_, 0);
    if (ptr == MAP_FAILED) {
      Close();
      return false;
    }
    data_ = static_cast<const uint8_t*>(ptr);
    size_ = static_cast<size_t>(st.st_size);
    return true;
#endif
  }

  void Close() {
#if REX_PLATFORM_WIN32
    if (data_) {
      UnmapViewOfFile(data_);
      data_ = nullptr;
    }
    if (mapping_) {
      CloseHandle(mapping_);
      mapping_ = nullptr;
    }
    if (file_ != INVALID_HANDLE_VALUE) {
      CloseHandle(file_);
      file_ = INVALID_HANDLE_VALUE;
    }
#else
    if (data_ && size_ > 0) {
      munmap(const_cast<uint8_t*>(data_), size_);
      data_ = nullptr;
    }
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
#endif
    size_ = 0;
  }

  const uint8_t* data() const { return data_; }
  size_t size() const { return size_; }
  bool is_open() const { return data_ != nullptr && size_ > 0; }

 private:
#if REX_PLATFORM_WIN32
  HANDLE file_ = INVALID_HANDLE_VALUE;
  HANDLE mapping_ = nullptr;
#else
  int fd_ = -1;
#endif
  const uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

}  // namespace

struct HdTexturePack::Impl {
  std::mutex state_mutex;
  std::mutex queue_mutex;
  std::mutex cache_mutex;
  std::condition_variable queue_cv;
  std::condition_variable idle_cv;

  std::atomic<bool> enabled{true};
  std::atomic<bool> available{false};
  std::atomic<uint64_t> generation{1};

  bool attempted_load = false;
  std::vector<std::filesystem::path> search_roots;
  std::filesystem::path pack_path;

  MappedPackFile mapped_file;
  uint32_t chunk_bytes = 0;
  uint64_t total_raw_bytes = 0;
  std::vector<PackEntry> entries;
  // Sorted O(1)-size pre-filter table of accepted (width, height, format) tuples.
  std::vector<FormatDimKey> dim_format_filter;
  // Maps XXH3-64 key -> first index inside sorted `entries`.
  std::unordered_map<uint64_t, uint32_t> index_by_key;

  // Worker pool state (protected by queue_mutex).
  bool stopping = false;
  bool prewarm_paused = false;
  size_t worker_count = 0;
  size_t inflight_count = 0;
  std::vector<std::thread> workers;
  std::deque<QueueJob> demand_queue;
  std::deque<QueueJob> prewarm_queue;
  std::unordered_set<LruKey, LruKeyHasher> queued_or_inflight;

  // Bounded decoded LRU cache (protected by cache_mutex).
  using LruList = std::list<std::pair<LruKey, std::shared_ptr<const DecodedTexture>>>;
  LruList lru_list;
  std::unordered_map<LruKey, LruList::iterator, LruKeyHasher> cache_map;
  std::array<std::shared_ptr<const DecodedTexture>, kRecentPinSlots> recent_pinned{};
  size_t recent_pin_cursor = 0;
  size_t cache_used_bytes = 0;
  size_t cache_budget_bytes = ComputeDefaultCacheBudgetBytes(QuerySystemRamBytes());
};

HdTexturePack::HdTexturePack() : impl_(new Impl()) {}

HdTexturePack::~HdTexturePack() {
  if (impl_) {
    Shutdown();
    delete impl_;
    impl_ = nullptr;
  }
}

void HdTexturePack::Shutdown() {
  if (!impl_) return;
  std::unique_lock<std::mutex> state_lock(impl_->state_mutex);
  CloseLocked(nullptr);
}

void HdTexturePack::SetSearchPaths(std::vector<std::filesystem::path> roots) {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  impl_->search_roots = std::move(roots);
  impl_->attempted_load = false;
}

void HdTexturePack::StartWorkersLocked() {
  if (!impl_->workers.empty() || !impl_->mapped_file.is_open()) {
    return;
  }
  const uint64_t total_ram = QuerySystemRamBytes();
  const size_t n = ComputeWorkerThreadCount(total_ram);
  {
    std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
    impl_->stopping = false;
    impl_->worker_count = n;
  }
  impl_->workers.reserve(n);
  for (size_t i = 0; i < n; ++i) {
    impl_->workers.emplace_back([this] { WorkerLoop(); });
  }
}

void HdTexturePack::StopWorkersLocked() {
  if (impl_->workers.empty()) {
    return;
  }
  {
    std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
    impl_->stopping = true;
    impl_->demand_queue.clear();
    impl_->prewarm_queue.clear();
  }
  impl_->queue_cv.notify_all();
  for (std::thread& t : impl_->workers) {
    if (t.joinable()) {
      t.join();
    }
  }
  impl_->workers.clear();
  {
    std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
    impl_->queued_or_inflight.clear();
    impl_->inflight_count = 0;
    impl_->worker_count = 0;
    impl_->stopping = false;
  }
}

void HdTexturePack::CloseLocked(const char* reason) {
  impl_->available.store(false, std::memory_order_release);
  StopWorkersLocked();
  {
    std::lock_guard<std::mutex> clock(impl_->cache_mutex);
    impl_->lru_list.clear();
    impl_->cache_map.clear();
    impl_->recent_pinned.fill(nullptr);
    impl_->cache_used_bytes = 0;
  }
  impl_->mapped_file.Close();
  impl_->entries.clear();
  impl_->dim_format_filter.clear();
  impl_->index_by_key.clear();
  impl_->chunk_bytes = 0;
  impl_->total_raw_bytes = 0;
  impl_->pack_path.clear();
  if (reason) {
    REXLOG_ERROR("[hd] Closed PS4 HD art pack for this session: {}", reason);
  }
}

void HdTexturePack::EnqueuePrewarmLocked(const std::filesystem::path& pack_path) {
  const std::filesystem::path json_path = pack_path.parent_path() / "peggle2_hd_index.json";
  std::ifstream jf(json_path);
  if (!jf.is_open()) {
    return;
  }
  std::string content((std::istreambuf_iterator<char>(jf)), std::istreambuf_iterator<char>());
  if (content.empty()) {
    return;
  }

  static constexpr const char* kPrewarmTags[] = {
      "TITLESCREEN",
      "INTERFACEMAINMENU",
      "COMMON",
      "LOADING",
  };

  size_t pos = 0;
  size_t total_queued_bytes = 0;
  const size_t max_prewarm_bytes = impl_->cache_budget_bytes / 2;
  std::vector<QueueJob> jobs;
  while ((pos = content.find("\"key\"", pos)) != std::string::npos) {
    const size_t q1 = content.find('"', pos + 5);
    if (q1 == std::string::npos) break;
    const size_t q2 = content.find('"', q1 + 1);
    if (q2 == std::string::npos) break;
    const size_t nkey = content.find("\"name\"", q2);
    if (nkey == std::string::npos || nkey - q2 > 128) {
      pos = q2 + 1;
      continue;
    }
    const size_t n1 = content.find('"', nkey + 6);
    if (n1 == std::string::npos) break;
    const size_t n2 = content.find('"', n1 + 1);
    if (n2 == std::string::npos) break;

    const std::string key_hex = content.substr(q1 + 1, q2 - (q1 + 1));
    const std::string name = content.substr(n1 + 1, n2 - (n1 + 1));
    pos = n2 + 1;

    bool want = false;
    for (const char* tag : kPrewarmTags) {
      if (ContainsAsciiCaseInsensitive(name, tag)) {
        want = true;
        break;
      }
    }
    if (!want || key_hex.empty() || key_hex.size() > 16) continue;

    char* endp = nullptr;
    const uint64_t key_val = std::strtoull(key_hex.c_str(), &endp, 16);
    if (endp == key_hex.c_str()) continue;

    const auto it = impl_->index_by_key.find(key_val);
    if (it == impl_->index_by_key.end()) continue;
    const PackEntry& entry = impl_->entries[it->second];
    if (total_queued_bytes + entry.raw_bytes > max_prewarm_bytes) {
      continue;
    }
    total_queued_bytes += entry.raw_bytes;
    jobs.push_back(QueueJob{{entry.key, entry.guest_width, entry.guest_height}, entry});
    if (jobs.size() >= 12) break;
  }

  if (!jobs.empty()) {
    std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
    for (const QueueJob& job : jobs) {
      if (impl_->queued_or_inflight.insert(job.lru_key).second) {
        impl_->prewarm_queue.push_back(job);
      }
    }
    impl_->queue_cv.notify_all();
  }
}

bool HdTexturePack::OpenLocked() {
  if (impl_->mapped_file.is_open()) {
    return true;
  }
  if (impl_->attempted_load) {
    return false;
  }
  impl_->attempted_load = true;

  std::vector<std::filesystem::path> roots = impl_->search_roots;
  const auto exe_dir = rex::filesystem::GetExecutableFolder();
  if (!exe_dir.empty()) {
    roots.push_back(exe_dir);
  }

  std::filesystem::path found_pack;
  std::filesystem::path found_idx;
  std::error_code ec;
  for (const auto& root : roots) {
    if (root.empty()) continue;
    const std::filesystem::path candidates[] = {
        root / "hd_textures" / "peggle2_hd.pack",
        root / "peggle2_hd.pack",
    };
    for (const auto& cand : candidates) {
      if (std::filesystem::is_regular_file(cand, ec)) {
        found_pack = cand;
        const auto idx_cand = cand.parent_path() / "peggle2_hd.idx";
        if (std::filesystem::is_regular_file(idx_cand, ec)) {
          found_idx = idx_cand;
        }
        break;
      }
    }
    if (!found_pack.empty()) break;
  }

  if (found_pack.empty()) {
    REXLOG_INFO("[hd] No PS4 1080p HD art pack (peggle2_hd.pack) found; using Xbox 360 art");
    return false;
  }

  if (!impl_->mapped_file.Open(found_pack)) {
    REXLOG_WARN("[hd] Failed to memory-map HD art pack '{}'", found_pack.string());
    return false;
  }

  uint32_t chunk_bytes = 0;
  uint64_t total_raw = 0;
  std::vector<PackEntry> entries;
  bool parsed = false;

  if (!found_idx.empty()) {
    std::vector<uint8_t> idx_bytes;
    if (ReadFileToBytes(found_idx, 16u << 20, idx_bytes)) {
      parsed = ParseP2hdHeaderAndEntries(idx_bytes.data(), idx_bytes.size(), chunk_bytes, entries,
                                         total_raw);
    }
  }
  if (!parsed) {
    parsed = ParseP2hdHeaderAndEntries(impl_->mapped_file.data(), impl_->mapped_file.size(),
                                       chunk_bytes, entries, total_raw);
  }
  if (!parsed || !ValidatePackOffsets(entries, impl_->mapped_file.size())) {
    impl_->mapped_file.Close();
    REXLOG_WARN("[hd] Invalid P2HD header/index or truncated pack in '{}'", found_pack.string());
    return false;
  }

  std::sort(entries.begin(), entries.end(), [](const PackEntry& a, const PackEntry& b) {
    if (a.key != b.key) return a.key < b.key;
    if (a.guest_width != b.guest_width) return a.guest_width < b.guest_width;
    return a.guest_height < b.guest_height;
  });

  impl_->index_by_key.clear();
  impl_->index_by_key.reserve(entries.size());
  std::vector<FormatDimKey> filter;
  filter.reserve(32);
  for (uint32_t i = 0; i < static_cast<uint32_t>(entries.size()); ++i) {
    impl_->index_by_key.try_emplace(entries[i].key, i);
    filter.push_back(
        FormatDimKey{entries[i].guest_width, entries[i].guest_height, kDefaultBc3Format});
  }
  std::sort(filter.begin(), filter.end());
  filter.erase(std::unique(filter.begin(), filter.end()), filter.end());

  impl_->pack_path = std::move(found_pack);
  impl_->chunk_bytes = chunk_bytes;
  impl_->total_raw_bytes = total_raw;
  impl_->entries = std::move(entries);
  impl_->dim_format_filter = std::move(filter);
  impl_->available.store(true, std::memory_order_release);

  StartWorkersLocked();
  if (impl_->enabled.load(std::memory_order_acquire)) {
    EnqueuePrewarmLocked(impl_->pack_path);
  }

  REXLOG_INFO(
      "[hd] Mapped PS4 HD art pack '{}': {} atlases ({:.1f} MB uncompressed BC3, LRU budget {} MB, "
      "{} decode workers)",
      impl_->pack_path.string(), impl_->entries.size(),
      static_cast<double>(impl_->total_raw_bytes) / (1024.0 * 1024.0),
      impl_->cache_budget_bytes >> 20, impl_->workers.size());
  return true;
}

bool HdTexturePack::EnsureLoaded() {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  return OpenLocked();
}

void HdTexturePack::SetEnabled(bool enabled) {
  const bool prev = impl_->enabled.exchange(enabled, std::memory_order_acq_rel);
  if (prev != enabled) {
    impl_->generation.fetch_add(1, std::memory_order_acq_rel);
    if (!enabled) {
      {
        std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
        for (const auto& job : impl_->demand_queue) impl_->queued_or_inflight.erase(job.lru_key);
        for (const auto& job : impl_->prewarm_queue) impl_->queued_or_inflight.erase(job.lru_key);
        impl_->demand_queue.clear();
        impl_->prewarm_queue.clear();
      }
      TrimScratchMemory();
    }
    REXLOG_INFO("[hd] Art Pack switched to {}", enabled ? "PS4 1080p HD" : "Xbox 360 Original");
  }
}

bool HdTexturePack::IsEnabled() const {
  return impl_->enabled.load(std::memory_order_acquire) &&
         impl_->available.load(std::memory_order_acquire);
}

bool HdTexturePack::IsAvailable() const {
  return impl_->available.load(std::memory_order_acquire);
}

size_t HdTexturePack::GetAtlasCount() const {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  return impl_->entries.size();
}

uint64_t HdTexturePack::GetTotalRawBytes() const {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  return impl_->total_raw_bytes;
}

std::string HdTexturePack::GetPackPath() const {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  return impl_->pack_path.string();
}

size_t HdTexturePack::GetCacheUsedBytes() const {
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
  return impl_->cache_used_bytes;
}

size_t HdTexturePack::GetCacheBudgetBytes() const {
  std::lock_guard<std::mutex> lock(impl_->cache_mutex);
  return impl_->cache_budget_bytes;
}

size_t HdTexturePack::GetWorkerCount() const {
  std::lock_guard<std::mutex> lock(impl_->state_mutex);
  return impl_->workers.size();
}

uint64_t HdTexturePack::GetGeneration() const {
  return impl_->generation.load(std::memory_order_acquire);
}

bool HdTexturePack::MatchesDimFormatFilter(uint32_t width, uint32_t height, uint32_t format) const {
  if (width == 0 || height == 0 || width > 0xFFFFu || height > 0xFFFFu) {
    return false;
  }
  const uint32_t resolved_fmt = (format == 0) ? kDefaultBc3Format : format;
  const FormatDimKey probe{static_cast<uint16_t>(width), static_cast<uint16_t>(height),
                           resolved_fmt};
  return std::binary_search(impl_->dim_format_filter.begin(), impl_->dim_format_filter.end(),
                            probe);
}

const PackEntry* HdTexturePack::FindEntryByKeyAndDims(uint64_t key, uint32_t width,
                                                      uint32_t height) const {
  const auto it = impl_->index_by_key.find(key);
  if (it == impl_->index_by_key.end()) {
    return nullptr;
  }
  const uint32_t n = static_cast<uint32_t>(impl_->entries.size());
  for (uint32_t i = it->second; i < n && impl_->entries[i].key == key; ++i) {
    const PackEntry& e = impl_->entries[i];
    if (e.guest_width == width && e.guest_height == height) {
      return &e;
    }
  }
  return nullptr;
}

bool HdTexturePack::DecodeEntryFromMappedPack(const PackEntry& entry, uint32_t chunk_bytes,
                                              const uint8_t* mapped_base, size_t mapped_size,
                                              std::shared_ptr<DecodedTexture>& out,
                                              const char*& error_reason_out) const {
  const uint64_t chunk_table_bytes = uint64_t(entry.chunks) * sizeof(uint32_t);
  if (!mapped_base || entry.chunks == 0 || entry.raw_bytes == 0 || entry.offset < 16 ||
      entry.offset > mapped_size || chunk_table_bytes > mapped_size - entry.offset) {
    error_reason_out = "invalid pack offset";
    return false;
  }

  auto decoded = std::make_shared<DecodedTexture>();
  decoded->key = entry.key;
  decoded->hash = entry.hash;
  decoded->guest_width = entry.guest_width;
  decoded->guest_height = entry.guest_height;
  decoded->hd_width = entry.hd_width;
  decoded->hd_height = entry.hd_height;
  decoded->raw_bytes = entry.raw_bytes;
  decoded->data.resize(entry.raw_bytes);

  const uint8_t* table_ptr = mapped_base + entry.offset;
  size_t cursor = static_cast<size_t>(entry.offset + chunk_table_bytes);
  size_t written = 0;

  for (uint32_t i = 0; i < entry.chunks; ++i) {
    uint32_t stored = 0;
    std::memcpy(&stored, table_ptr + size_t(i) * sizeof(uint32_t), sizeof(uint32_t));
    const size_t expected =
        std::min(static_cast<size_t>(chunk_bytes), static_cast<size_t>(entry.raw_bytes) - written);
    if (stored == 0 || stored > expected || cursor > mapped_size ||
        stored > mapped_size - cursor) {
      error_reason_out = "truncated or invalid compressed chunk";
      return false;
    }
    const uint8_t* src = mapped_base + cursor;
    if (stored == expected) {
      std::memcpy(decoded->data.data() + written, src, stored);
    } else if (Lz4DecompressBlock(src, stored, decoded->data.data() + written, expected) !=
               static_cast<int64_t>(expected)) {
      error_reason_out = "corrupt LZ4 chunk";
      return false;
    }
    cursor += stored;
    written += expected;
  }

  if (written != entry.raw_bytes || XXH3_64bits(decoded->data.data(), entry.raw_bytes) != entry.hash) {
    error_reason_out = "XXH3 checksum mismatch while decoding HD atlas";
    return false;
  }
#if REX_PLATFORM_IOS
  if (native_renderer::IsNativeRendererActive() && entry.hd_width <= 4096 && entry.hd_height <= 4096) {
    native_renderer::ExpandHdAtlas(decoded->data.data(), entry.hd_width, entry.hd_height, decoded->rgba);
  }
#endif
  out = std::move(decoded);
  return true;
}

void HdTexturePack::PausePrewarm(bool paused) {
  {
    std::lock_guard lock(impl_->queue_mutex);
    impl_->prewarm_paused = paused;
  }
  if (!paused) impl_->queue_cv.notify_all();
}

void HdTexturePack::WorkerLoop() {
  ConfigureBackgroundThread();
#if REX_PLATFORM_IOS
  pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
  for (;;) {
    QueueJob job;
    {
      std::unique_lock<std::mutex> qlock(impl_->queue_mutex);
      impl_->queue_cv.wait(qlock, [this] {
        return impl_->stopping || !impl_->demand_queue.empty() ||
               (!impl_->prewarm_paused && !impl_->prewarm_queue.empty());
      });
      if (impl_->stopping) {
        return;
      }
      if (!impl_->demand_queue.empty()) {
        job = impl_->demand_queue.front();
        impl_->demand_queue.pop_front();
      } else {
        job = impl_->prewarm_queue.front();
        impl_->prewarm_queue.pop_front();
      }
      ++impl_->inflight_count;
    }

    const uint8_t* mapped_base = impl_->mapped_file.data();
    const size_t mapped_size = impl_->mapped_file.size();
    const uint32_t chunk_bytes = impl_->chunk_bytes;

    std::shared_ptr<DecodedTexture> decoded;
    const char* err_reason = nullptr;
    const bool ok =
        impl_->available.load(std::memory_order_acquire) &&
        DecodeEntryFromMappedPack(job.entry, chunk_bytes, mapped_base, mapped_size, decoded,
                                  err_reason);

    if (ok && decoded) {
      std::lock_guard<std::mutex> clock(impl_->cache_mutex);
      if (decoded->CacheBytes() <= impl_->cache_budget_bytes &&
          impl_->cache_map.find(job.lru_key) == impl_->cache_map.end()) {
        while (impl_->cache_used_bytes + decoded->CacheBytes() > impl_->cache_budget_bytes &&
               !impl_->lru_list.empty()) {
          const auto& victim = impl_->lru_list.back();
          impl_->cache_used_bytes -= victim.second->CacheBytes();
          impl_->cache_map.erase(victim.first);
          impl_->lru_list.pop_back();
        }
        impl_->lru_list.emplace_front(job.lru_key, decoded);
        impl_->cache_map[job.lru_key] = impl_->lru_list.begin();
        impl_->cache_used_bytes += decoded->CacheBytes();
      }
    } else if (!ok && err_reason && impl_->available.load(std::memory_order_acquire)) {
      REXLOG_ERROR("[hd] Async decode failed for key {:016X}: {}", job.lru_key.key, err_reason);
      impl_->available.store(false, std::memory_order_release);
    }

    {
      std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
      impl_->queued_or_inflight.erase(job.lru_key);
      if (impl_->inflight_count > 0) {
        --impl_->inflight_count;
      }
      if (impl_->demand_queue.empty() && impl_->prewarm_queue.empty() &&
          impl_->inflight_count == 0) {
        impl_->idle_cv.notify_all();
      }
    }
  }
}

LookupStatus HdTexturePack::AcquireDecoded(uint32_t guest_width, uint32_t guest_height,
                                           uint32_t row_pitch_bytes, uint32_t format,
                                           const uint8_t* guest_data, size_t guest_data_bytes,
                                           std::shared_ptr<const DecodedTexture>& tex_out,
                                           rex::graphics::HostTextureOverrideInfo* info_out) {
  tex_out.reset();
  if (!IsEnabled()) {
    return LookupStatus::kMiss;
  }
  // O(1) pre-filter rejects mismatched dimensions & non-BC3 formats before hashing guest RAM.
  if (!MatchesDimFormatFilter(guest_width, guest_height, format)) {
    return LookupStatus::kMiss;
  }
  const uint64_t key =
      HashGuestLinearBc3(guest_width, guest_height, row_pitch_bytes, guest_data, guest_data_bytes);
  if (key == 0) {
    return LookupStatus::kMiss;
  }
  return AcquireDecodedByKey(key, guest_width, guest_height, tex_out, info_out);
}

LookupStatus HdTexturePack::AcquireDecodedByKey(uint64_t pack_key, uint32_t guest_width,
                                                uint32_t guest_height,
                                                std::shared_ptr<const DecodedTexture>& tex_out,
                                                rex::graphics::HostTextureOverrideInfo* info_out) {
  tex_out.reset();
  if (!IsAvailable() || pack_key == 0) {
    return LookupStatus::kMiss;
  }
  const PackEntry* entry = FindEntryByKeyAndDims(pack_key, guest_width, guest_height);
  if (!entry) {
    return LookupStatus::kMiss;
  }
  if (info_out) {
    info_out->hd_width = entry->hd_width;
    info_out->hd_height = entry->hd_height;
    info_out->raw_bytes = entry->raw_bytes;
    info_out->pack_key = entry->key;
  }

  const LruKey lru_key{pack_key, guest_width, guest_height};
  {
    std::lock_guard<std::mutex> clock(impl_->cache_mutex);
    const auto it = impl_->cache_map.find(lru_key);
    if (it != impl_->cache_map.end()) {
      impl_->lru_list.splice(impl_->lru_list.begin(), impl_->lru_list, it->second);
      tex_out = it->second->second;
#if REX_PLATFORM_IOS
      // Native callers own the decoded atlas. Only Xenos needs a pin between Query and ReadData.
      if (!native_renderer::IsNativeRendererActive())
#endif
      {
        impl_->recent_pinned[impl_->recent_pin_cursor++ % kRecentPinSlots] = tex_out;
      }
      return LookupStatus::kReady;
    }
    for (const auto& pinned : impl_->recent_pinned) {
      if (pinned && pinned->key == pack_key && pinned->guest_width == guest_width &&
          pinned->guest_height == guest_height) {
        tex_out = pinned;
        return LookupStatus::kReady;
      }
    }
  }

  if (!IsEnabled()) {
    return LookupStatus::kMiss;
  }

  // Enqueue onto high-priority demand queue (capped & deduplicated) and return immediately.
  {
    std::lock_guard<std::mutex> qlock(impl_->queue_mutex);
    // A queued prewarm must never block a visible atlas during thermal throttling.
    if (impl_->prewarm_paused && impl_->demand_queue.size() < kMaxPendingDemandQueue) {
      auto& jobs = impl_->prewarm_queue;
      auto it = std::find_if(jobs.begin(), jobs.end(),
                             [&](const QueueJob& job) { return job.lru_key == lru_key; });
      if (it != jobs.end()) {
        impl_->demand_queue.push_back(*it);
        jobs.erase(it);
        impl_->queue_cv.notify_one();
      }
    }
    if (!impl_->stopping && impl_->queued_or_inflight.find(lru_key) == impl_->queued_or_inflight.end()) {
      if (impl_->demand_queue.size() < kMaxPendingDemandQueue) {
        impl_->queued_or_inflight.insert(lru_key);
        impl_->demand_queue.push_back(QueueJob{lru_key, *entry});
        impl_->queue_cv.notify_one();
      }
    }
  }
  return LookupStatus::kPending;
}

rex::graphics::HostTextureOverrideStatus HdTexturePack::Query(
    const rex::graphics::HostTextureOverrideRequest& request,
    rex::graphics::HostTextureOverrideInfo& info_out) {
  std::shared_ptr<const DecodedTexture> tex;
  const LookupStatus status =
      AcquireDecoded(request.width, request.height, request.row_pitch_bytes, request.format,
                     request.guest_data, request.guest_data_bytes, tex, &info_out);
  return static_cast<rex::graphics::HostTextureOverrideStatus>(status);
}

rex::graphics::HostTextureOverrideStatus HdTexturePack::QueryKey(
    uint64_t pack_key, uint32_t width, uint32_t height,
    rex::graphics::HostTextureOverrideInfo& info_out) {
  std::shared_ptr<const DecodedTexture> tex;
  const LookupStatus status = AcquireDecodedByKey(pack_key, width, height, tex, &info_out);
  return static_cast<rex::graphics::HostTextureOverrideStatus>(status);
}

bool HdTexturePack::ReadDataByKey(uint64_t pack_key, uint32_t width, uint32_t height,
                                  uint8_t* dst_data, size_t dst_bytes) {
  if (!dst_data || dst_bytes == 0 || pack_key == 0 || !IsAvailable()) {
    return false;
  }
  std::shared_ptr<const DecodedTexture> tex;
  {
    std::lock_guard<std::mutex> clock(impl_->cache_mutex);
    const LruKey lru_key{pack_key, width, height};
    const auto it = impl_->cache_map.find(lru_key);
    if (it != impl_->cache_map.end()) {
      impl_->lru_list.splice(impl_->lru_list.begin(), impl_->lru_list, it->second);
      tex = it->second->second;
    } else {
      for (const auto& pinned : impl_->recent_pinned) {
        if (pinned && pinned->key == pack_key && pinned->guest_width == width &&
            pinned->guest_height == height) {
          tex = pinned;
          break;
        }
      }
    }
  }
  if (!tex || dst_bytes < tex->raw_bytes || tex->data.size() < tex->raw_bytes) {
    return false;
  }
  std::memcpy(dst_data, tex->data.data(), tex->raw_bytes);
  return true;
}

bool HdTexturePack::ReadData(const rex::graphics::HostTextureOverrideRequest& request,
                             const rex::graphics::HostTextureOverrideInfo& info, uint8_t* dst_data,
                             size_t dst_bytes) {
  return ReadDataByKey(info.pack_key, request.width, request.height, dst_data, dst_bytes);
}

void HdTexturePack::TrimScratchMemory() {
  std::lock_guard<std::mutex> clock(impl_->cache_mutex);
  impl_->recent_pinned.fill(nullptr);
  impl_->lru_list.clear();
  impl_->cache_map.clear();
  impl_->cache_used_bytes = 0;
}

void HdTexturePack::WaitForIdleForTests() {
  std::unique_lock<std::mutex> qlock(impl_->queue_mutex);
  impl_->idle_cv.wait(qlock, [this] {
    return impl_->stopping ||
           (impl_->demand_queue.empty() && impl_->prewarm_queue.empty() &&
            impl_->inflight_count == 0);
  });
}

void HdTexturePack::SetCacheBudgetBytesForTests(size_t bytes) {
  std::lock_guard<std::mutex> clock(impl_->cache_mutex);
  impl_->cache_budget_bytes = bytes;
  while (impl_->cache_used_bytes > impl_->cache_budget_bytes && !impl_->lru_list.empty()) {
    const auto& victim = impl_->lru_list.back();
    impl_->cache_used_bytes -= victim.second->CacheBytes();
    impl_->cache_map.erase(victim.first);
    impl_->lru_list.pop_back();
  }
}

HdTexturePack& GetHdTexturePack() {
  static HdTexturePack instance;
  return instance;
}

}  // namespace peggle2::hd
