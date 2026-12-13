#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
GUI_PY="$SCRIPT_DIR/tools/magical_masters/installer_gui.py"

if [ ! -f "$GUI_PY" ]; then
  echo "ERROR: Could not find $GUI_PY" >&2
  exit 1
fi

if ! command -v python3 >/dev/null 2>&1; then
  echo "ERROR: python3 is required. Install python3 + python3-tk and retry." >&2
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
