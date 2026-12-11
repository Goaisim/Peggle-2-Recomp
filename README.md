# Peggle 2 Recompilation

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/2465-peggle-2/)

Static Xbox 360 recompilation of *Peggle 2* powered by [ReXGlue](https://github.com/rexglue/rexglue-sdk) with native **Windows (x64 D3D12 / Vulkan)** and **iOS (ARM64 Metal)** builds. Built with gemini 4 neon assistance

> **No retail game files are included or distributed.** Both releases ship asset-free; you must supply your own legally dumped copy of *Peggle 2* (Xbox 360).

## Downloads & Launcher Support

Download the latest rolling prerelease packages (`latest-windows`, `latest-ios`) or versioned releases (`v*`) from the [Releases](../../releases) page:

- **Windows (`Peggle2-Windows-x64.zip`)**: x64 D3D12 & Vulkan with AMD FSR 1.0 upscaling/sharpening, integrated-GPU RTV/FBO fastpath, 40/60/72/120/144/Uncapped FPS modes (`1.00x` guest physics speed), and bundled **`recomplauncher.json`** for [RecompLauncher](https://recomplauncher.com) (Level 2 SDK: automated game verification, in-launcher settings, cache clearing, and `RECOMPLAUNCHER_DATA` save/log isolation).
- **iOS (`Peggle2-iOS.ipa`)**: Unsigned ARM64 Metal build; sideload with AltStore / SideStore / Sideloadly preserving `extended-virtual-addressing` and `increased-memory-limit` entitlements.
- Linux, Android, and macOS are coming soon (though i dont have a mac so i cant promise great performance without help in issues)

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
   - Press **F1** in-game for Graphics (**D3D12** / **Vulkan**, **FSR 1.0**, **EDRAM Mode**, **40 Hz** / **VSync**), Controls, HUD, and **Change Game Source**.

### iOS (ARM64)
1. Sideload `Peggle2-iOS.ipa` onto your iPhone/iPad (iOS 16+).
2. Provide game files using either option:
   - **Native in-app picker**: Tap **Select Game Folder** or **Select .ISO / .XEX File** on first launch (saved via security-scoped bookmark; iOS App Sandbox requires choosing the containing folder or a single `.iso`/STFS file rather than an isolated `Default.xex`).
   - **Files app**: Copy your extracted files, `.iso`, or XBLA container into `Files -> On My iPhone -> Peggle 2 -> game`.
3. Use the vertical right pillarbox column for touch **FIRE (A)**, **B**, **Start**, **HUD**, and **F1 Menu** (touch-friendly Settings + **Change Game Source** anytime).

### ROADMAP:
1. Native Renderer (possibly done this weekend/ seeing great progress)
2. All Platforms (Linux early thanks to [Danrarbc](https://github.com/Danrarbc) 
3. Simplified and Stylized Menus (Planned for this weekend)
4. ~~Cheats (Infinite Balls, Infinite Power Up Ball, All Purple, Green, Orange, or Blue Pegs, Beat Level Instantly, and more [Please Reccomend More])~~ DONE
5. Mods (Mainly Texture Based, and Possibly Character Based Editing)
6. Custom Levels (with an external level creator)
7. ~~Add DLC from Xbox One/PS4 Version~~ DONE (Simplifying Process Tommorow and Uploading)
8. Browser Support???
9. Android Tv Support???
10. Crashing Achievement Bug Fix (planned for this weekend)

### ALSO
Make sure to report all bugs that you find in issues. i have tested the game on my iPhone 16 Pro, my Powerspec g910, my asus rog strix g 16, my friends legion go original, and a school provided windows laptop with minimal specs. all perform well as of now, and small graphical glitches appear on the iOS version. also make sure to give recommendations. im also making a blitz the league II recomp, and am willing to do more recomps, just not more then two actively maintained at once. so once i flesh out both peggle 2 and blitzII, i will work on another game, which might be the ps3 game PAIN. Thank you for viewing!

## Credits & License

- Built on [ReXGlue](https://github.com/rexglue/rexglue-sdk) by Tom Clay and the [Xenia](https://xenia.jp) project by Ben Vanik & contributors.
- Released under the [MIT License](LICENSE).
- PS4 DLC and Texture Implementation from ChanseyIsTheBest Peggle2-nx Port
