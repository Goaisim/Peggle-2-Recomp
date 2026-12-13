# Magical Masters Local Asset-Pack & HD Texture Builder

Non-destructive local converter for backporting PS4 *Peggle 2: Magical Masters Edition* (`CUSA00743`) content (Windy, Jimmy Lightning, 6 costumes per master, videos, Wwise SFX/music, and 362 1080p HD atlases) into **Peggle2Recomp**.

**No copyrighted retail assets are stored in or committed to this repository.**

## License & Attribution

This directory (`tools/magical_masters/`) is licensed under **GNU GPL-3.0-or-later** ([LICENSE](LICENSE)) and adapts the RSB/RTON/PTX/Wwise and HD atlas converter modules from [ChanseyIsTheBest/peggle2-nx](https://github.com/ChanseyIsTheBest/peggle2-nx) (`Copyright (c) 2026 ChanseyIsTheBest`). See `/MAGICAL_MASTERS_INTEGRATION_PLAN.md` for details on the root repository boundary.

## Requirements

- Python 3.10+ (with `tkinter` for GUI mode)
- Python packages: `pillow`, `numpy`, `lz4`, `xxhash`, `cryptography` (one-click install via GUI **"Install Missing Packages"**)
- `ffmpeg` with ATRAC9 (`dec_atrac9`) support (needed for `--content sound,music`; auto-detected via `PATH`, `FFMPEG` env var, `C:\ffmpeg\ffmpeg.exe`, or `--ffmpeg`; also detects `vgmstream-cli`)
- User-supplied game dumps:
  1. **Xbox 360 base:** folder containing `main.rsb`, direct `main.rsb`, or XBLA STFS container (`LIVE` / `PIRS` / `CON `)
  2. **PS4 *Magical Masters Edition* (`CUSA00743`):** PS4 **fPKG** (`.pkg` using public `00000000000000000000000000000000` passcode — zero external `orbis` tools needed) OR extracted `CUSA00743` directory (containing `game_data/main.rsb` or `main.rsb`). *Note: retail-encrypted `.pkg`s require extraction first; the 1 MB DLC `.pkg`s contain only PSN entitlement records.*

## One-Click GUI Installer
- **Windows:** `Install_Magical_Masters.bat` (or **F1 -> Install / Setup Magical Masters...** in-game)
- **Linux:** `./Install_Magical_Masters.sh` (or **F1 -> Install / Setup Magical Masters...** in-game)

## Commands

### 1. Dry-run dependency & source check
```powershell
python tools/magical_masters/build.py --check --x360 .\game --ps4 <path_to_CUSA00743_dir>
```

### 2. Self-test (synthetic suite + optional read-only Xbox 360 RSB check)
```powershell
python tools/magical_masters/build.py --selftest --x360 .\game
```

### 3. Probe an `.rsb` archive (e.g., check whether an Xbox One `.rsb` matches `CUSA00743`)
```powershell
python tools/magical_masters/build.py --probe <path_to_dir_or_main.rsb>
```

### 4. Build non-destructive overlay + 1080p HD texture pack
```powershell
python tools/magical_masters/build.py --x360 .\game --ps4 <path_to_CUSA00743_dir> --out .\out\magical_masters
```

Outputs (never modifying `./game/`):
- `<out>/mods/magical_masters/main.rsb` and `manifest.json`
- `<out>/hd_textures/peggle2_hd.pack`, `peggle2_hd.txt`, and `peggle2_hd_index.json`
