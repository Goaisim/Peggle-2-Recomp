# Magical Masters Integration Plan (Phase 2 Spec)

This document captures Phase 1 deep-read findings from `ChanseyIsTheBest/peggle2-nx` (`_ref_peggle2_nx/`, local-only ignored clone) and specifies the Phase 2 integration into `C:\Peggle2Recomp` (Windows Vulkan/D3D12 + iOS Metal) with zero edits to `peggle2/generated/default/*.cpp` and zero retail assets committed.

---

## 1. Phase 1 Findings Summary

### 1.1 Xbox 360 Base Archive Compatibility Check
- Verified [game/main.rsb](file:///c:/Peggle2Recomp/game/main.rsb): `917,962,752` bytes, SHA-256 `58CE837FCB8A12A3B414C645F050F00D14206D199D3798BDD53516A64012FCD6`, RSB v4 big-endian (`rsb1`), `1,539` files, `404` packets, `206` composites, `237` PTX (`fmt=0,5`), `720` resources, Wwise codecs `0x0166` (XMA2) / `0xFFFF` (Vorbis), 5 base masters (`Bjorn`, `Lort`, `Berg`, `Gnorman`, `Ulna`).
- Exact match to the base Xbox 360 archive expected by `peggle2-nx` (`_ref_peggle2_nx/docs/peggle2-notes.md`).

### 1.2 PS4 `CUSA00743` & Content Patch Pipeline (`tools/magical_masters/`)
- **PS4 source layout:** The 1 MB PS4 DLC `.pkg`s contain PSN entitlements only; all content lives inside the base `CUSA00743` package's `game_data/main.rsb` (~2.31 GB, little-endian RSB v4 `1bsr`, `1080` resources, Morton `8x8` block-tiled BC3 `(0,3,1,4,2,5)`, Wwise v88 LE banks, ATRAC9 `0xFFFC`).
- **Xbox One `.rsb` note:** No Xbox One `.rsb` archive is present in this workspace to verify offline; `tools/magical_masters/sources.py` provides `probe_rsb()` / `--probe` to verify magic, endianness, `res` tags, `MASTERS.JSON`, PTX `fmt`, and Wwise codec tags before building.
- **Content flags (`--content costumes,jimmy,windy,levels,strings,multiplayer,select,videos,sound,music`):**
  - `costumes`: Ports Garden & Spooky costume composites for the 5 launch masters (`<group>_Costumes_{Garden,Spooky}`), appends to `PROPERTIES\MASTERS.JSON`, scales 1080p textures to 720p (`2/3x`), repacks BC3 atlases.
  - `windy`: Adds `Fairy` (`PurplePegs`), `PACKAGES\PURPLEPEGS.RTON`, `Masters_Wendy_*`, `Masters_Wendy_Shared`, `FairyareaBackground`, `MASTERS.JSON` entry.
  - `jimmy`: Adds `Jimmy` (`MultiBall`), `PACKAGES\MULTIBALL.RTON` (dropping 7 PS4-only keys `m_FrenzyStyleName`, `m_FeverStyleName`, `m_SlowdownAudioEventName`, `m_cDimShade`, `m_fSlowdownRange`, `m_FrenzyStylePoints`, `m_FeverStylePoints`), `Masters_Jimmy_Shared` (renaming `IMAGE_LIGHTNING1..4` to `IMAGE_JIMMY_LIGHTNING1..4`), `DesertBackground`, `MASTERS.JSON` entry.
  - `levels`: Merges PS4 `DLC001` non-`focusAction` Adventure areas (Windy & Jimmy, 10 levels + 10 trials each) into `STORY_NAME_ADVENTURE` as areas 7–8, remapping overlapping thumbnail IDs to `*_PS4`, extending `InterfaceAreaSelect` & `LevelThumbnails`, adding `BACKGROUNDS.JSON`, `CHALLENGES.JSON`, `DIALOGS.JSON`, `BG_*`, and `LoadingThread` level/script files.
  - `strings`: Merges missing/empty entries in all `STRINGS\STRINGS.XML` language files.
  - `multiplayer`: Extends `Characters` & `MultiplayerInGameCharacters`, scaling Windy/Jimmy lobby portraits to Xbox 360's `270x282` (`IMAGE_MASTERS_BJORN_MULTIPLAYER_LOBBY_COSTUME1`).
  - `select`: Adds `POPANIM_MASTERS_{WENDY,JIMMY}_MASTER_SELECT_{BUTTON,COSTUMES}`, swaps the 5 launch masters' 4-costume animations for PS4's 6-costume animations + `MasterSelectBlades` panel.
  - `videos`: Replaces silent Xbox 360 `WENDY_INTRO`/`JIMMY_INTRO` and adds `CHALLENGE_INTRO_{WENDY,JIMMY}` `.BK2` + `SUBTITLES\*.JSON`.
  - `sound` & `music`: Merges Wwise v88 trees into `GLOBAL_DATA.BNK` (preserving 360 mix/objects where identical, remapping missing Init busses), decodes ATRAC9 (`0xFFFC`) via `ffmpeg -cpuflags 0` to 16-bit big-endian PCM (`0xFFFE`, `24 kHz` SFX in banks / streamed `> 400 KiB`; `32 kHz` music streamed in `StreamingWaves` with `300 ms` look-ahead), adds `FAIRYAREA_COMMON`, `JimmySounds`, and `DESERT_COMMON` banks.
  - `unlocks`: Strips `requiredPurchase*` gates from `PROPERTIES\UNLOCKS.JSON` while retaining gameplay progression requirements.

### 1.3 1080p HD Art Replacement (`peggle2_hd.pack` `P2HD` v1)
- Binary format (`P2HD`, v1, `CHUNK = 262144` bytes):
  - Header (16 bytes LE): `<4I` (`0x44483250`, `1`, `entry_count`, `262144`).
  - Sorted index (`40 * count` bytes LE): `<QQQII4H` (`key = XXH3_64` of `(gw//4)*(gh//4)*16` raw Xbox 360 BC3 atlas bytes, `offset`, `hd_hash = XXH3_64`, `raw_bytes`, `chunk_count`, `gw`, `gh`, `hw`, `hh`).
  - Payload per entry: `chunk_count * uint32` sizes followed by LZ4-block compressed 256 KiB BC3 chunks (`chunk_size == want` means stored uncompressed).
- Because guest UVs are normalized `[0, 1]`, substituting a `1.5x` (`hw x hh`) BC3 atlas built from matched/premultiplied PS4 1080p sprites preserves all sprite coordinates with zero UV shader changes.

### 1.4 License Audit & Attribution Boundary
- **`_ref_peggle2_nx/LICENSE`** & **`THIRD_PARTY_NOTICES.md`:** `peggle2-nx` `tools/`, `app/`, `tests/`, `docs/` are **GPL-3.0** (`Copyright (c) 2026 ChanseyIsTheBest`).
- **`Peggle2Recomp` root ([LICENSE](file:///c:/Peggle2Recomp/LICENSE)):** Currently **MIT** (`Copyright (c) 2026 Goaisim`).
- **Phase 1 enforcement:** Adapted converter scripts live isolated inside [tools/magical_masters/](file:///c:/Peggle2Recomp/tools/magical_masters/) under [tools/magical_masters/LICENSE](file:///c:/Peggle2Recomp/tools/magical_masters/LICENSE) (**GPL-3.0-or-later**) with explicit SPDX headers and attribution to `ChanseyIsTheBest/peggle2-nx`.
- **Phase 2 requirement:** For C++ in `peggle2/src/magical_masters.cpp` & `peggle2/src/hd_texture_pack.*`, either (a) implement clean-room from the documented offsets/tables below to keep `peggle2/` MIT, or (b) apply GPL-3.0 to the distribution/source if any `peggle2-nx` C++ source files (`app/src/dlc/*`, `peggle2_hd_pack.*`) are directly adapted.

---

## 2. Exact C++ Hook Table for `peggle2/src/magical_masters.cpp`

Because [peggle2/generated/default/peggle2_pch.h](file:///c:/Peggle2Recomp/peggle2/generated/default/peggle2_pch.h) uses weak function aliases (`__imp__sub_XXXXXXXX` original, strong `extern "C" REX_FUNC(sub_XXXXXXXX)` override), **zero edits to `peggle2/generated/default/*.cpp` are required**, including replacing the 5 functions `peggle2-nx` previously patched via Python scripts (`costume_states.py` and `mp_masters.py`). Runtime thunks use `runtime->function_dispatcher()->AllocateThunk(...)` (verified in [function_dispatcher.h](file:///c:/Project/rexglue-sdk/include/rex/system/function_dispatcher.h#L85-L92)).

| Guest Address / Symbol | Role in Magical Masters | Hook Mechanism (Phase 2) | Existing `peggle2/src/` Conflict Check |
|---|---|---|---|
| `sub_82874588` | Static class initializer (`MultiBall` registration) | Post-call wrapper (`REX_FUNC`): register `PurplePegs` class + extended `MultiBall` when MM active | **None** |
| `sub_821B23D8` | `MultiBall` reflection / class ctor | Wrapper replacing/extending vtable (`kClassVariable = 0x82D91E6C`, vtable `0x820D49F4`, renderer `0x820D4ACC`) | **None** |
| `sub_821B4148` | `MultiBall` factory | Wrapper spawning extended Jimmy `MultiBall` object + lightning effects (`IMAGE_JIMMY_LIGHTNING1..4`) | **None** |
| `sub_821B24B0` | `MultiBall` symbol/property registrar | Wrapper declaring PS4 `MultiBall` properties & strings | **None** |
| `sub_821F8AB0` | `SingleplayerMasterSelectScene` layout placer | Pre-call adjustment when `*(self + 388) > 6`: set `kMainRowCount = 5` (`0x82D92794`), `altRowOrigin = (565, 1163)`, `altRowStep = (465, 0)` | **None** (note: update `ScreenWatcher` hitboxes below) |
| `sub_821F8390` | Master Select costume animation state init | Full `extern "C" REX_FUNC` override (replaces `costume_states.py` patch): loop count `6` when `POPANIM_MASTERS_WENDY_MASTER_SELECT_COSTUMES` exists; costumes `5..6` map unlocked-only states `25..27`, `28..30` | **None** |
| `sub_821F9618` / `sub_821F95A0` | Costume picture enable / disable (`~50`-line functions) | Full `extern "C" REX_FUNC` overrides (replaces `costume_states.py` patch): map costume `5..6` idle states (`26`, `29`) and locked fallback (`5`) | **None** |
| `sub_82206AC0` | `MultiplayerLobbyLayout` button builder | Full `extern "C" REX_FUNC` override (replaces `mp_masters.py` patch): extend loop past `5` up to `7` masters + `Allocate` 32B `g_extra` placeholders | **None** |
| `sub_82207658` | `MultiplayerLobbyLayout` placeholder placer | Full `extern "C" REX_FUNC` override (replaces `mp_masters.py` patch): insert buttons `5..6` into placeholder map + apply PS4 `kPs4Masters[8][2]`, `kPs4Pips[4][2]`, `kPs4Options` | **None** |
| `sub_822346A8` | `MultiplayerLobbyLayout` widget place helper | Wrapper: guard null `placeholder`, apply `0.8f * ArtScale()` scale on lobby row buttons | **None** |
| `sub_8245E890` | Guest texture row-copy job (async loader) | Optional wrapper: notify texture cache / Metal `GetTexture` invalidation if physical address reused across levels | **None** (not hooked in `peggle2/src/`) |

### Conflict Check vs. Existing `peggle2` Features
- **60 Hz Speed Fix (`3d08fe7`):** [main.cpp](file:///c:/Peggle2Recomp/peggle2/src/main.cpp#L3033-L3068) hooks `sub_8242F2C8` and `sub_8243CE30` so the second simulation update per frame runs only on 30 Hz catch-up swaps (`PaceGuestSimSecondStep()`). All Windy (`kTick = 1/60s`) and Jimmy power updates run inside the guest simulation tick loop, so 60 Hz pacing runs them at exact `1.00x` speed automatically (unlike `peggle2-nx`'s codegen-time `fps_updates.py` helper).
- **F1 Cheats Menu ([cheats.cpp](file:///c:/Peggle2Recomp/peggle2/src/cheats.cpp#L22-L29)):** Hooks `sub_821D1140`, `sub_821CBFC0`, `sub_821CD820`, `sub_821CDDF8`, `sub_821D0898`, `sub_821CDED0`, `sub_822B8190`, `sub_8215EC30` — disjoint from every DLC hook. Note on **All Power-Ups + Windy (`PurplePegs`)**: in [cheats.cpp](file:///c:/Peggle2Recomp/peggle2/src/cheats.cpp#L235-L257), `EnsureMasterPowerReady` computes `min_turns = (per_green > 0) ? per_green : 1`. Because Windy sets `mTurns = -1` (always on at `state = 2` vs. standard active `state = 3`), check `master_power_state` handling on Windy so `EnsureMasterPowerReady` does not re-call `Activate` every shot when `PurplePegs` stays permanently active (`state == 2`).
- **ScreenWatcher ([rex_engine_monitor.cpp](file:///c:/Peggle2Recomp/peggle2/src/rex_engine_monitor.cpp#L635-L699)):** Disjoint at C++ hook level (`main.cpp` hooks input/UI/turret functions). However, for click-to-target mouse/touch UI helpers, Phase 2 must dynamically append Windy/Jimmy boxes to `kMasterSelectBoxes` (`MASTER_5/6`), adjust `kMpLocalDuelBoxes` for the 8 PS4 MP master slots, and allow `kAdventureBoxes` carousel progression to Adventure Areas 7–8 when Magical Masters content is mounted.
- **F1 Settings Table ([main.cpp](file:///c:/Peggle2Recomp/peggle2/src/main.cpp#L334-L403)):** Add 2 entries to `kSettingEntries` (updating `kMenuItemCount` from `15` -> `17` on iOS and `17` -> `19` on Desktop):
  1. `magical_masters`: `ON` / `OFF` (**Restart Required**, auto-disabled if `mods/magical_masters/main.rsb` is absent)
  2. `art_pack`: `PS4 1080p HD` / `Xbox 360 Original` (hot-swaps live; auto-disabled with hint if `hd_textures/peggle2_hd.pack` is absent)

---

## 3. VFS Overlay Design (`Runtime::SetupVfs`)

In `C:\Project\rexglue-sdk`, [VirtualFileSystem::ResolvePath](file:///c:/Project/rexglue-sdk/src/filesystem/virtual_file_system.cpp#L137-L152) linearly searches `devices_` and stops on the **first** device matching `mount_path` (`\Device\Harddisk0\Partition1`, symlinked to `game:` and `d:`), while [Runtime::SetupVfs](file:///c:/Project/rexglue-sdk/src/system/runtime.cpp#L309-L336) creates one `Device` (`HostPathDevice`, `StfsContainerDevice`, or `DiscImageDevice`). Registering two devices at `Partition1` will not merge them.

### Recommended Overlay Architecture (Minimal Diff)
1. **SDK-side or app-side VFS wrapper (`OverlayDevice : public rex::filesystem::Device`):**
   - Takes `(mount_path, upper_host_dir, std::unique_ptr<Device> lower_device, bool enabled)`.
   - `ResolvePath(rel_path)`: when `enabled && upper_->ResolvePath(rel_path)` returns non-null, serve from `mods/magical_masters/` (e.g., `main.rsb`); otherwise delegate seamlessly to `lower_device` (serving `Default.xex` and unmodified base files from folder, `.iso`, or STFS container).
   - Fallback when `Magical Masters Content: OFF` (or `mods/magical_masters/main.rsb` is missing): `enabled = false`, pure pass-through to `game/` (`lower_device`).
2. **Path Resolution (Windows & iOS):**
   - **Desktop (Windows/macOS/Linux):** Search `<exe_dir>/mods/magical_masters`, `<cwd>/mods/magical_masters`, `<game_data_root>/../mods/magical_masters`, and `C:/Peggle2Recomp/mods/magical_masters` (or user config override in `peggle2.toml`).
   - **iOS:** Search `<Documents>/mods/magical_masters/` (user-imported via Files app) with bundle fallback, mirroring `ResolveGameDataFolder` ([main.cpp](file:///c:/Peggle2Recomp/peggle2/src/main.cpp#L5204-L5211)).
3. **Runtime Safety:** Because `main.rsb` is indexed into guest RAM once during startup, `Magical Masters Content: ON/OFF` changes in F1 Settings save to `peggle2.toml` and display `(Restart Required)` matching existing `graphics_api` UX ([main.cpp](file:///c:/Peggle2Recomp/peggle2/src/main.cpp#L4899-L4907)), triggering `RestartWindowsAppWithToml()` if the user confirms restart. Guest DLC hooks check both `g_opt_magical_masters` and actual mod presence (`HasResource("POPANIM_MASTERS_WENDY_...")`) so vanilla `game/` never misbehaves.

---

## 4. Toggleable Host HD Texture Cache & VRAM Safety Design

All three backends share one host pack reader (`Peggle2HdPack`, thread-safe index binary-search via `std::lower_bound` on sorted `key` + `guest_width` + `guest_height`, buffered chunk decompression, optional CRC check on load).

### 4.1 Lookup Key & Hash Alignment (Critical!)
- `peggle2_hd.pack` keys each 720p BC3 atlas (`format == k_DXT4_5`, `width >= 64`, `height >= 64`) by `XXH3_64` over the first `raw_bc3_bytes = (width / 4) * (height / 4) * 16` raw RSB bytes (big-endian/physical RAM order before Xenos `kEndian8in16` swap; row pitch `== width / 4 * 16` for power-of-two BC3 atlases `>= 64px` wide).
- When `Art Pack` == `PS4 1080p HD` (and `peggle2_hd.pack` is loaded):
  1. **`VulkanTextureCache` ([vulkan/texture_cache.cpp](file:///c:/Project/rexglue-sdk/src/graphics/vulkan/texture_cache.cpp#L1205-L1259)) & `D3D12TextureCache` ([d3d12/texture_cache.cpp](file:///c:/Project/rexglue-sdk/src/graphics/d3d12/texture_cache.cpp#L1572-L1663)):**
     - During `CreateTexture(TextureKey key)`, if `key.format == k_DXT4_5` (`dimension == k2DOrStacked`, `!key.scaled_resolve`, power-of-two `>= 64x64`), translate guest physical base page `(key.base_page << 12)` from `shared_memory().memory()` and compute `XXH3_64` over `(key.GetWidth() / 4) * (key.GetHeight() / 4) * 16` bytes.
     - If `hd_pack->Find(hash, width, height)` matches, allocate the `VkImage` (`VK_FORMAT_BC3_UNORM_BLOCK` / `_SRGB`) or `ID3D12Resource` (`DXGI_FORMAT_BC3_UNORM` / `_SRGB`) directly at `(hd_width, hd_height)` and tag the `VulkanTexture` / `D3D12Texture` as `is_hd_override = true` (skipping Xenos tiled/scaled-resolve compute shaders inside `LoadTextureDataFromResidentMemoryImpl`, instead staging-copying the decompressed linear BC3 blocks from `peggle2_hd.pack` directly into the `Upload`/`CopyDest` resource with row pitch `(hd_width / 4) * 16`).
     - When `Art Pack == Xbox 360 Original`, skip `hd_pack->Find(...)` and allocate/load guest `(width, height)` normally.
  2. **iOS Metal ([peggle2/ios/rexvideo_metal.mm](file:///c:/Peggle2Recomp/peggle2/ios/rexvideo_metal.mm#L2040-L2085)):**
     - `GetTexture` **already computes** `new_hash = XXH3_64bits(src_bytes, extent)` (`line 2060`)!
     - Hash `raw_bc3_bytes = std::min<uint32_t>(extent, (width / 4) * (height / 4) * 16)` when `fetch.format == k_DXT4_5` and query `hd_pack->Find(...)`.
     - If matched and `art_pack == kArtPackHd`, allocate `MTLTextureDescriptor` at `(hd_width, hd_height)` with `MTLPixelFormatBC3_RGBA` (when `supportsBCTextureCompression`, else existing CPU BC3->RGBA8 decode path) and upload linear HD BC3 rows (`bytesPerRow = (hd_width / 4) * 16`), skipping Xenos block untile/endian-swap! Also track `entry.hd_mode_gen` so toggling `Art Pack` invalidates only affected atlas entries without recreating dynamic/video textures.

### 4.2 Hot-Swap (`Art Pack` F1 Toggle)
- Changing `Art Pack` (`PS4 1080p HD` <-> `Xbox 360 Original`) sets an atomic generation counter (`g_hd_art_generation++`).
- At the safe start of the next frame (after command queue drain / idle sync):
  - **Vulkan / D3D12:** Call `TextureCache::DestroyAllTextures()` + clear descriptor caches; the very next draw repopulates textures cleanly at the newly selected resolution (verified pattern in `peggle2-notes.md` line 1951).
  - **iOS Metal:** Compare `entry.hd_mode_gen != g_hd_art_generation` on cached entries inside `GetTexture`, releasing old `id<MTLTexture>` slots and recreating them cleanly on demand.

### 4.3 VRAM & Memory Budget Safety (iPhone & Intel Iris Xe)
- `362` HD BC3 atlases total ~`5.6 GB` uncompressed (`~843 MB` LZ4 on disk), so **never preload all HD atlases into RAM or VRAM**.
- **Peak working set:** At most `~15–25` atlases are resident in any single level/screen (~`250–450 MB` BC3 on GPU).
- **Streaming & decompression caps:**
  - Decode from `peggle2_hd.pack` strictly on demand using a reusable scratch buffer sized to `max(entry.raw_bytes)` (largest single atlas ~`22.5 MB`–`36 MB`), rather than pinning decompressed copies in host RAM.
  - Enforce a hard upload throttle / staging budget on Windows (`<= 1–2` HD atlas uploads per draw or `64 MB` staging cap so Vulkan/D3D12 upload ring buffers never OOM) and respect `texture_cache_memory_limit_soft` / `hard` LRU eviction when jumping quickly between Adventure areas.
  - **iPhone (4–6 GB unified RAM / Jetsam limit) & Intel Iris Xe (shared system memory):**
    - On iOS, default a conservative LRU HD texture budget (e.g. `512 MB` soft / `768 MB` hard GPU+CPU cap; evict oldest-frame HD atlases across menu transitions, and automatically downscale or fall back gracefully to `Xbox 360 Original` on `didReceiveMemoryWarning` / failed `MTLTexture` allocation instead of crashing Jetsam!).
    - Note for iOS Metal devices lacking BC3 hardware (`!supportsBCTextureCompression`, pre-A14/simulator or constrained): auto-disable HD BC3->RGBA8 CPU expansion (`4x` larger VRAM per atlas = ~`90–144 MB` per 4K atlas!) unless explicitly overridden, or warn in F1 Settings.
    - Keep `peggle2_hd.pack` outside RAM (random-access `FILE*` / POSIX `pread`) on both iOS and Windows so the `~843 MB` file adds near-zero RSS (~`20 KB` sorted index table).
