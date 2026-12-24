# Peggle 2 Recompilation

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/2465-peggle-2/)

Static Xbox 360 recompilation of *Peggle 2* powered by [ReXGlue](https://github.com/rexglue/rexglue-sdk) with native **Windows (x64 D3D12 / Vulkan)**, **Linux (x64 / ARM64 Vulkan — early support thanks to [Danrarbc](https://github.com/Danrarbc))**, and **iOS (ARM64 Metal)** builds. Built with gemini 4 neon assistance and astra 6.3

> **No retail game files are included or distributed.** Both releases ship asset-free; you must supply your own legally dumped copy of *Peggle 2* (Xbox 360).

## Downloads & Launcher Support

Download the latest rolling prerelease packages (`latest-windows`, `latest-ios`) or versioned releases (`v*`) from the [Releases](../../releases) page:

- **Windows (`Peggle2-Windows-x64.zip`)**: x64 D3D12 & Vulkan with AMD FSR 1.0 upscaling/sharpening, integrated-GPU RTV/FBO fastpath, 40/60/72/120/144/Uncapped FPS modes (`1.00x` guest physics speed), bundled **`Install_Magical_Masters.bat`**, and **`recomplauncher.json`** for [RecompLauncher](https://recomplauncher.com) (Level 2 SDK: automated game verification, in-launcher settings, cache clearing, and `RECOMPLAUNCHER_DATA` save/log isolation).
- **Linux (`UNIX AND NOT APPLE`)**: x64 / ARM64 Vulkan support with SDL3 window input tracking (`HostKeyTracker` mouse aiming, keyboard controls, F1 menu), shared-memory unlinking, and **`Install_Magical_Masters.sh`**.
- **iOS (`Peggle2-iOS.ipa`)**: Unsigned ARM64 Metal build; sideload with AltStore / SideStore / Sideloadly preserving `extended-virtual-addressing` and `increased-memory-limit` entitlements.
- Android and macOS are coming soon (though i dont have a mac so i cant promise great performance without help in issues)

## Supplying Your Game Files

Supported Xbox 360 *Peggle 2* (`58411436`) formats on both platforms:
- **Extracted game folder** containing `Default.xex` and `main.rsb`
- **Xbox 360 `.iso`** image (GDFX)
- **Single-file XBLA STFS container** (`LIVE` / `PIRS` / `CON `)

### Windows x64
1. Install through **RecompLauncher** or extract `Peggle2-Windows-x64.zip` anywhere.
2. Launch `peggle2.exe`:
   - **First-launch picker**: Click **Browse Folder...** or **Browse ISO / XEX / XBLA...** when prompted. Your selection is saved to `peggle2.toml` (`game_path`) for future launches.
   - **Auto-detect**: Place your game folder, `.iso`, or XBLA container inside a `./game/` folder next to `peggle2.exe`.
   - **CLI / Drag-and-drop**: Run `peggle2.exe --game "<path>"` or drag a folder, `.iso`, XBLA container, or `Default.xex` onto `peggle2.exe`.
   - Switch F1 tabs with LB/RB, Q/E, Tab, or a click. Use the D-pad, left stick, or arrows to move and adjust. A or Enter selects. B or Esc closes. F6 toggles ScreenWatcher outlines while F1 is open and recording during play.
   - **Extras** controls guide sounds and the desktop startup movie. Skip with A, Start, Esc, or a click. Set `PEGGLE_SKIP_INTRO=1` to bypass it. The optional `startup_intro_path` in `peggle2_settings.ini` accepts an absolute or executable-relative 1280�720 MPEG-PS file with MPEG-1 video and MP2 audio. The decoder is [PL_MPEG](https://github.com/phoboslab/pl_mpeg) (MIT).
   - Press **F1** in-game for Graphics (**D3D12** / **Vulkan**, **FSR 1.0**, **EDRAM Mode**, **40 Hz** / **VSync**), Controls, HUD, and **Change Game Source**.

### iOS (ARM64)
1. Sideload `Peggle2-iOS.ipa` onto your iPhone/iPad (iOS 16+).
2. Provide game files using either option:
   - **Native in-app picker**: Tap **Select Game Folder** or **Select .ISO / .XEX File** on first launch (saved via security-scoped bookmark; iOS App Sandbox requires choosing the containing folder or a single `.iso`/STFS file rather than an isolated `Default.xex`).
   - **Files app**: Copy your extracted files, `.iso`, or XBLA container into `Files -> On My iPhone -> Peggle 2 -> game`.
3. Use the vertical right pillarbox column for touch **FIRE (A)**, **B**, **Start**, **HUD**, and **F1 Menu** (touch-friendly Settings, **Import Magical Masters Pack...**, and **Change Game Source** anytime).

## Magical Masters DLC & PS4 1080p HD Pack (Optional One-Click Setup)
Non-destructively add **Windy**, **Jimmy Lightning**, 6 costumes per master, Adventure areas 7–8, ATRAC9 music/SFX, and **362 async-streamed 1080p HD atlases** (`mods/magical_masters/` + `hd_textures/peggle2_hd.pack`) using your own PS4 *CUSA00743* **fPKG** (`.pkg`) or extracted folder:
- **Windows:** Double-click `Install_Magical_Masters.bat` or click **Install / Setup Magical Masters...** in the **F1** menu (zero prerequisites — auto-bootstraps an isolated portable Python 3.13 with `tkinter` + required packages, static `ffmpeg`, and `vgmstream-cli` into `tools\magical_masters\.portable\` or `%RECOMPLAUNCHER_DATA%\tools_portable\`).
- **Linux:** Run `./Install_Magical_Masters.sh` or click **Install / Setup Magical Masters...** in the **F1** menu (zero prerequisites on `x86_64` / `aarch64` — auto-bootstraps standalone Python 3.13 + packages, static `ffmpeg`, and `vgmstream-cli` via `curl` + `tar`, with system `python3` fallback).
- **iOS:** Build on Windows/Linux and transfer or pick your output folder via **F1 -> Import Magical Masters Pack...**.
- **CLI:** `python tools/magical_masters/build.py --x360 ./game --ps4 <CUSA00743.pkg_or_dir> --out ./game`

*(Direct `.pkg` extraction supports PS4 fake PKGs / fPKGs using only the public all-zero `00000000000000000000000000000000` passcode; zero Sony retail keys are shipped or used.)*

### ROADMAP:
1. ~~Native Renderer~~ DONE
2. All Platforms (Linux early thanks to [Danrarbc](https://github.com/Danrarbc) 
3. Simplified and Stylized Menus
4. ~~Cheats (Infinite Balls, Infinite Power Up Ball, All Purple, Green, Orange, or Blue Pegs, Beat Level Instantly, and more [Please Reccomend More])~~ DONE
5. Mods (Mainly Texture Based, and Possibly Character Based Editing)
6. Custom Levels (with an external level creator)
7. ~~Add DLC from Xbox One/PS4 Version~~ DONE
8. Browser Support???
9. Android Tv Support???
10. ~~Crashing Achievement Bug Fix~~ DONE???

### ALSO
Make sure to report all bugs that you find in issues. i have tested the game on my iPhone 16 Pro, my Powerspec g910, my asus rog strix g 16, my friends legion go original, and a school provided windows laptop with minimal specs. all perform well as of now, and small graphical glitches appear on the iOS version. also make sure to give recommendations. im also making a blitz the league II recomp, and am willing to do more recomps, just not more then two actively maintained at once. so once i flesh out both peggle 2 and blitzII, i will work on another game, which might be the ps3 game PAIN. Thank you for viewing!

## Building the desktop Vulkan renderer

Before building ReXGlue at `f5337cd`, apply [the SDL Vulkan fix](peggle2/sdl-vulkan.patch) inside its initialized SDL submodule. This guards uniform buffer and descriptor allocations. Windows CI applies it automatically. For local Windows and Linux builds, run this from the Peggle repository root and rebuild the SDK or its static SDL library.

```sh
git -C /path/to/rexglue-sdk/thirdparty/sdl3 apply "$PWD/peggle2/sdl-vulkan.patch"
```

## Credits & License

- Built on [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and the [Xenia](https://xenia.jp) project by Ben Vanik & contributors.
- Released under the [MIT License](LICENSE).
- PS4 DLC and Texture Implementation adapted from [ChanseyIsTheBest/peggle2-nx](https://github.com/ChanseyIsTheBest/peggle2-nx) (GPL-3.0).
- AI development assistance from OpenAI Codex and Google Antigravity.
- Early Linux port, `HostKeyTracker` desktop input, shutdown cleanup, and POSIX synchronization fixes contributed by [Danrarbc](https://github.com/Danrarbc) (#4).
