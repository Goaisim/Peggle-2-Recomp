#!/bin/sh
set -eu

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
MM_DIR="$SCRIPT_DIR/tools/magical_masters"
GUI_PY="$MM_DIR/installer_gui.py"

if [ ! -f "$GUI_PY" ]; then
  echo "ERROR: Could not find $GUI_PY" >&2
  exit 1
fi

if [ -n "${RECOMPLAUNCHER_DATA:-}" ]; then
  PORTABLE_DIR="${RECOMPLAUNCHER_DATA}/tools_portable"
else
  PORTABLE_DIR="$MM_DIR/.portable"
fi

UNAME_S="$(uname -s)"
UNAME_M="$(uname -m)"
PY_TRIPLE=""
FF_URL=""
VGM_URL=""

case "$UNAME_S:$UNAME_M" in
  Linux:x86_64|Linux:amd64)
    PY_TRIPLE="x86_64-unknown-linux-gnu"
    FF_URL="https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-linux64-gpl.tar.xz"
    VGM_URL="https://github.com/vgmstream/vgmstream-releases/releases/download/nightly/vgmstream-linux-cli.tar.gz"
    ;;
  Linux:aarch64|Linux:arm64)
    PY_TRIPLE="aarch64-unknown-linux-gnu"
    FF_URL="https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-linuxarm64-gpl.tar.xz"
    ;;
  Darwin:arm64|Darwin:aarch64)
    PY_TRIPLE="aarch64-apple-darwin"
    ;;
  Darwin:x86_64)
    PY_TRIPLE="x86_64-apple-darwin"
    ;;
esac

resolve_py_url() {
  PY_TAG="20261215"
  PY_URL_PINNED="https://github.com/astral-sh/python-build-standalone/releases/download/${PY_TAG}/cpython-3.13.18%2B${PY_TAG}-${PY_TRIPLE}-install_only_stripped.tar.gz"
  if command -v curl >/dev/null 2>&1; then
    LATEST_JSON="$(curl -fsSL --retry 2 "https://raw.githubusercontent.com/astral-sh/python-build-standalone/latest-release/latest-release.json" 2>/dev/null || true)"
    TAG="$(printf '%s' "$LATEST_JSON" | sed -n 's/.*"tag"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' | head -n 1)"
    if [ -n "$TAG" ]; then
      ASSET_URL="$(curl -fsSL --retry 2 "https://api.github.com/repos/astral-sh/python-build-standalone/releases/tags/${TAG}" 2>/dev/null \
        | sed -n "s/.*\"browser_download_url\"[[:space:]]*:[[:space:]]*\"\([^\"]*cpython-3\.13\.[0-9][0-9]*[^\"/]*-${PY_TRIPLE}-install_only_stripped\.tar\.gz\)\".*/\1/p" \
        | head -n 1)"
      if [ -n "$ASSET_URL" ]; then
        printf '%s' "$ASSET_URL"
        return 0
      fi
    fi
  fi
  printf '%s' "$PY_URL_PINNED"
}

if [ "${PEGGLE_MM_DRY_RUN:-0}" = "1" ]; then
  echo "PORTABLE_DIR=$PORTABLE_DIR"
  echo "PY_TRIPLE=$PY_TRIPLE"
  echo "FF_URL=$FF_URL"
  echo "VGM_URL=$VGM_URL"
  exit 0
fi

PY_BIN="$PORTABLE_DIR/python/bin/python3"
if [ ! -x "$PY_BIN" ] && [ -n "$PY_TRIPLE" ] && command -v curl >/dev/null 2>&1 && command -v tar >/dev/null 2>&1; then
  TMP_DIR="$PORTABLE_DIR/_tmp"
  mkdir -p "$TMP_DIR"
  PY_URL="$(resolve_py_url)"
  echo "[Portable] Downloading standalone Python 3.13 ($PY_TRIPLE)..."
  if curl -fL --retry 3 --retry-delay 2 -A "Peggle2Recomp/1.0" -o "$TMP_DIR/py.tar.gz" "$PY_URL"; then
    rm -rf "$PORTABLE_DIR/python"
    mkdir -p "$TMP_DIR/py_stage"
    tar -xzf "$TMP_DIR/py.tar.gz" -C "$TMP_DIR/py_stage"
    if [ -x "$TMP_DIR/py_stage/python/bin/python3" ]; then
      mv "$TMP_DIR/py_stage/python" "$PORTABLE_DIR/python"
    fi
  fi
  rm -rf "$TMP_DIR"
fi

if [ -x "$PY_BIN" ]; then
  if ! "$PY_BIN" -c "import tkinter, PIL, numpy, lz4.block, xxhash, cryptography" >/dev/null 2>&1; then
    echo "[Portable] Installing Python packages..."
    "$PY_BIN" -m pip install --upgrade --no-warn-script-location Pillow numpy lz4 xxhash cryptography || true
  fi
fi

if [ ! -x "$PORTABLE_DIR/ffmpeg/ffmpeg" ] && [ -n "$FF_URL" ] && ! command -v ffmpeg >/dev/null 2>&1; then
  if command -v curl >/dev/null 2>&1 && command -v tar >/dev/null 2>&1; then
    TMP_DIR="$PORTABLE_DIR/_tmp"
    mkdir -p "$TMP_DIR/ff_stage" "$PORTABLE_DIR/ffmpeg"
    echo "[Portable] Downloading static ffmpeg..."
    if curl -fL --retry 3 --retry-delay 2 -A "Peggle2Recomp/1.0" -o "$TMP_DIR/ffmpeg.tar.xz" "$FF_URL"; then
      tar -xJf "$TMP_DIR/ffmpeg.tar.xz" -C "$TMP_DIR/ff_stage" || true
      FF_FOUND="$(find "$TMP_DIR/ff_stage" -type f -name ffmpeg | head -n 1 || true)"
      if [ -n "$FF_FOUND" ]; then
        cp "$FF_FOUND" "$PORTABLE_DIR/ffmpeg/ffmpeg"
        chmod +x "$PORTABLE_DIR/ffmpeg/ffmpeg"
      fi
    fi
    rm -rf "$TMP_DIR"
  fi
fi

if [ ! -x "$PORTABLE_DIR/vgmstream/vgmstream-cli" ] && [ -n "$VGM_URL" ] && ! command -v vgmstream-cli >/dev/null 2>&1; then
  if command -v curl >/dev/null 2>&1 && command -v tar >/dev/null 2>&1; then
    TMP_DIR="$PORTABLE_DIR/_tmp"
    mkdir -p "$TMP_DIR/vgm_stage" "$PORTABLE_DIR/vgmstream"
    echo "[Portable] Downloading vgmstream-cli..."
    if curl -fL --retry 3 --retry-delay 2 -A "Peggle2Recomp/1.0" -o "$TMP_DIR/vgm.tar.gz" "$VGM_URL"; then
      tar -xzf "$TMP_DIR/vgm.tar.gz" -C "$TMP_DIR/vgm_stage" || true
      VGM_FOUND="$(find "$TMP_DIR/vgm_stage" -type f -name vgmstream-cli | head -n 1 || true)"
      if [ -n "$VGM_FOUND" ]; then
        VGM_SRC_DIR="$(dirname -- "$VGM_FOUND")"
        cp -a "$VGM_SRC_DIR"/* "$PORTABLE_DIR/vgmstream/" 2>/dev/null || cp "$VGM_FOUND" "$PORTABLE_DIR/vgmstream/vgmstream-cli"
        chmod +x "$PORTABLE_DIR/vgmstream/vgmstream-cli"
      fi
    fi
    rm -rf "$TMP_DIR"
  fi
fi

PATH="$PORTABLE_DIR/ffmpeg:$PORTABLE_DIR/vgmstream:$PATH"
export PATH

if [ -x "$PY_BIN" ] && "$PY_BIN" -c "import tkinter" >/dev/null 2>&1; then
  exec "$PY_BIN" "$GUI_PY" "$@"
fi

if ! command -v python3 >/dev/null 2>&1; then
  echo "ERROR: Could not bootstrap portable Python and python3 is not installed." >&2
  exit 1
fi

if ! python3 -c "import tkinter" >/dev/null 2>&1; then
  echo "ERROR: Python Tkinter (python3-tk) is not installed." >&2
  echo "Ubuntu/Debian: sudo apt install python3-tk" >&2
  echo "Fedora:        sudo dnf install python3-tkinter" >&2
  echo "Arch:          sudo pacman -S tk" >&2
  exit 1
fi

exec python3 "$GUI_PY" "$@"
