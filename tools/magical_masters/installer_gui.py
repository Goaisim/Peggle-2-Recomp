# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross-platform Tkinter one-click installer GUI for Peggle 2: Magical Masters & 1080p HD Pack."""

import argparse
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, scrolledtext, ttk

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(SCRIPT_DIR, '..', '..'))
if SCRIPT_DIR not in sys.path:
    sys.path.insert(0, SCRIPT_DIR)

import at9
import build as mm_build
import sources

REQUIRED_PIP_PACKAGES = ('pillow', 'numpy', 'lz4', 'xxhash', 'cryptography')


def _read_game_root_from_toml(toml_path):
    try:
        with open(toml_path, 'r', encoding='utf-8', errors='replace') as f:
            for line in f:
                m = re.match(r'^\s*game_data_root\s*=\s*["\']([^"\']+)["\']', line)
                if m:
                    return m.group(1)
    except Exception:
        pass
    return ''


def detect_default_x360_path():
    """Auto-detect an Xbox 360 game folder / main.rsb cleanly across Windows and Linux."""
    candidates = []
    if sys.platform == 'win32':
        local_app = os.environ.get('LOCALAPPDATA', '')
        if local_app:
            candidates.append(_read_game_root_from_toml(os.path.join(local_app, 'Peggle2Recomp', 'peggle2.toml')))
    else:
        xdg = os.environ.get('XDG_DATA_HOME', os.path.expanduser('~/.local/share'))
        candidates.append(_read_game_root_from_toml(os.path.join(xdg, 'Peggle2Recomp', 'peggle2.toml')))

    exe_dir = os.path.dirname(os.path.abspath(sys.argv[0]))
    for base in (os.getcwd(), exe_dir, REPO_ROOT):
        candidates.append(_read_game_root_from_toml(os.path.join(base, 'peggle2.toml')))
        candidates.append(os.path.join(base, 'game'))
        candidates.append(base)

    for cand in candidates:
        if not cand:
            continue
        p = os.path.abspath(cand)
        if os.path.isfile(os.path.join(p, 'main.rsb')) or os.path.isfile(os.path.join(p, 'Default.xex')):
            return p
        try:
            resolved, kind, _ = sources.resolve_x360_source(p, extract_stfs=False)
            if resolved and kind != 'missing':
                return p
        except Exception:
            pass
    default_game = os.path.join(REPO_ROOT, 'game')
    return default_game if os.path.isdir(default_game) else ''


def detect_default_output_dir(x360_path):
    """Pick the live game output root where Peggle 2 expects mods/ and hd_textures/."""
    if x360_path:
        ap = os.path.abspath(x360_path)
        if os.path.isdir(ap):
            return ap
        return os.path.dirname(ap)
    game_dir = os.path.join(REPO_ROOT, 'game')
    if os.path.isdir(game_dir):
        return game_dir
    return os.path.join(os.getcwd(), 'game')


class InstallerApp:
    def __init__(self, root, initial_x360='', initial_out=''):
        self.root = root
        self.root.title('Peggle 2 — Magical Masters & 1080p HD Pack Installer')
        self.root.minsize(760, 620)
        self._queue = queue.Queue()
        self._proc = None
        self._busy = False
        self._missing_py = []

        detected_x360 = initial_x360 or detect_default_x360_path()
        detected_out = initial_out or detect_default_output_dir(detected_x360)

        self.var_x360 = tk.StringVar(value=detected_x360)
        self.var_ps4 = tk.StringVar(value='')
        self.var_out = tk.StringVar(value=detected_out)
        self.var_do_mod = tk.BooleanVar(value=True)
        self.var_do_hd = tk.BooleanVar(value=True)
        self.var_jobs = tk.IntVar(value=max(1, (os.cpu_count() or 2) - 1))
        self.var_ps4_status = tk.StringVar(value='Select a PS4 CUSA00743 fPKG (.pkg) or extracted folder')
        self.var_deps = tk.StringVar(value='Checking dependencies...')
        self.var_progress = tk.StringVar(value='Ready')

        self._build_ui()
        self._refresh_deps()
        self._on_x360_changed()
        self.root.after(100, self._poll_queue)
        self.root.protocol('WM_DELETE_WINDOW', self._on_close)

    def _build_ui(self):
        pad = {'padx': 10, 'pady': 5}
        main = ttk.Frame(self.root, padding=12)
        main.pack(fill='both', expand=True)

        hdr = ttk.Label(
            main,
            text='Peggle 2: Magical Masters DLC + PS4 1080p HD Art Installer',
            font=('Segoe UI', 13, 'bold') if sys.platform == 'win32' else ('TkDefaultFont', 13, 'bold'),
        )
        hdr.pack(anchor='w', pady=(0, 4))
        ttk.Label(
            main,
            text='Direct PS4 fPKG decryption (0000...0000 passcode) & multi-core 1080p HD builder — non-destructive overlay.',
        ).pack(anchor='w', pady=(0, 8))

        # Dependencies frame
        dep_frame = ttk.LabelFrame(main, text='1. Dependencies (Python + Audio Tools)', padding=8)
        dep_frame.pack(fill='x', pady=4)
        ttk.Label(dep_frame, textvariable=self.var_deps, wraplength=600, justify='left').pack(side='left', fill='x', expand=True)
        self.btn_install_deps = ttk.Button(dep_frame, text='Install Missing Packages', command=self._install_missing_deps)
        self.btn_install_deps.pack(side='right', padx=(8, 0))
        self.ffmpeg = ''
        self.skip_media = tk.BooleanVar()
        media = ttk.Frame(main)
        media.pack(fill='x')
        ttk.Button(media, text='Browse for local ffmpeg.exe...',
                   command=self._browse_ffmpeg).pack(side='left')
        ttk.Checkbutton(media, text='Skip video/audio transcode (omit videos, sound and music)',
                        variable=self.skip_media).pack(side='left', padx=8)

        # Sources frame
        src_frame = ttk.LabelFrame(main, text='2. Game Sources & Output', padding=8)
        src_frame.pack(fill='x', pady=4)
        src_frame.columnconfigure(1, weight=1)

        ttk.Label(src_frame, text='Xbox 360 Source:').grid(row=0, column=0, sticky='w', **pad)
        x_entry = ttk.Entry(src_frame, textvariable=self.var_x360)
        x_entry.grid(row=0, column=1, sticky='ew', padx=4, pady=4)
        x_entry.bind('<FocusOut>', lambda _e: self._on_x360_changed())
        x_btns = ttk.Frame(src_frame)
        x_btns.grid(row=0, column=2, sticky='e', pady=4)
        ttk.Button(x_btns, text='Folder...', command=self._browse_x360_dir).pack(side='left', padx=2)
        ttk.Button(x_btns, text='XBLA / RSB...', command=self._browse_x360_file).pack(side='left', padx=2)

        ttk.Label(src_frame, text='PS4 CUSA00743:').grid(row=1, column=0, sticky='w', **pad)
        p_entry = ttk.Entry(src_frame, textvariable=self.var_ps4)
        p_entry.grid(row=1, column=1, sticky='ew', padx=4, pady=4)
        p_entry.bind('<FocusOut>', lambda _e: self._inspect_ps4())
        p_btns = ttk.Frame(src_frame)
        p_btns.grid(row=1, column=2, sticky='e', pady=4)
        ttk.Button(p_btns, text='fPKG (.pkg)...', command=self._browse_ps4_pkg).pack(side='left', padx=2)
        ttk.Button(p_btns, text='Folder...', command=self._browse_ps4_dir).pack(side='left', padx=2)

        ttk.Label(src_frame, textvariable=self.var_ps4_status, foreground='#1f5a99').grid(
            row=2, column=1, columnspan=2, sticky='w', padx=4
        )

        ttk.Label(src_frame, text='Install Output Dir:').grid(row=3, column=0, sticky='w', **pad)
        ttk.Entry(src_frame, textvariable=self.var_out).grid(row=3, column=1, sticky='ew', padx=4, pady=4)
        ttk.Button(src_frame, text='Browse...', command=self._browse_out).grid(row=3, column=2, sticky='e', padx=2, pady=4)

        # Options frame
        opt_frame = ttk.LabelFrame(main, text='3. Components & Performance', padding=8)
        opt_frame.pack(fill='x', pady=4)
        ttk.Checkbutton(
            opt_frame,
            text='Magical Masters DLC Overlay (Windy, Jimmy, Costumes, Levels, Audio -> mods/magical_masters/)',
            variable=self.var_do_mod,
        ).pack(anchor='w')
        row_hd = ttk.Frame(opt_frame)
        row_hd.pack(fill='x', pady=(4, 0))
        ttk.Checkbutton(
            row_hd,
            text='PS4 1080p HD Art Pack (362 BC3 atlases -> hd_textures/peggle2_hd.pack)',
            variable=self.var_do_hd,
        ).pack(side='left')
        ttk.Label(row_hd, text='CPU Workers:').pack(side='left', padx=(16, 4))
        ttk.Spinbox(row_hd, from_=1, to=max(1, os.cpu_count() or 16), width=4, textvariable=self.var_jobs).pack(side='left')

        # Actions & Progress
        act_frame = ttk.Frame(main)
        act_frame.pack(fill='x', pady=8)
        self.btn_run = ttk.Button(act_frame, text='Build & Install', command=self._start_build)
        self.btn_run.pack(side='left')
        self.btn_cancel = ttk.Button(act_frame, text='Cancel', command=self._cancel_build, state='disabled')
        self.btn_cancel.pack(side='left', padx=8)
        ttk.Label(act_frame, textvariable=self.var_progress).pack(side='right')

        self.progress = ttk.Progressbar(main, orient='horizontal', mode='determinate', maximum=100)
        self.progress.pack(fill='x', pady=(0, 6))

        self.log = scrolledtext.ScrolledText(main, height=14, state='disabled', wrap='word')
        self.log.pack(fill='both', expand=True)

    def _append_log(self, text):
        self.log.configure(state='normal')
        self.log.insert('end', text)
        self.log.see('end')
        self.log.configure(state='disabled')

    def _browse_ffmpeg(self):
        path = filedialog.askopenfilename(title='Choose FFmpeg', filetypes=[('FFmpeg', 'ffmpeg.exe'), ('All files', '*')])
        if path:
            self.ffmpeg = path
            self._refresh_deps()

    def _refresh_deps(self):
        deps = mm_build._check_dependencies(self.ffmpeg)
        parts = []
        missing = []
        for label, pkg_name in (
            ('Pillow', 'pillow'),
            ('numpy', 'numpy'),
            ('lz4', 'lz4'),
            ('xxhash', 'xxhash'),
            ('cryptography', 'cryptography'),
        ):
            ok, msg = deps.get(label, (False, 'MISSING'))
            tag = 'OK' if ok else 'MISSING'
            parts.append(f'{label}: {tag}')
            if not ok or 'recommended' in msg.lower():
                if not ok:
                    missing.append(pkg_name)
                elif label == 'cryptography':
                    # pycryptodome works; only auto-queue cryptography if cryptography itself is absent
                    try:
                        import cryptography  # noqa: F401
                    except ImportError:
                        missing.append('cryptography')

        ff_ok, ff_path = deps['ffmpeg']
        vgm_ok, vgm = deps.get('vgmstream-cli', (False, None))
        if not vgm_ok:
            vgm = None
        ff_note = f'ffmpeg: {ff_path}' if ff_ok else 'ffmpeg: missing (browse or skip media)'
        if not ff_ok and os.name == 'nt':
            ff_note += ' - automatic download on build'
        if not ff_ok and vgm:
            ff_note += f' (vgmstream-cli found at {vgm})'
        elif vgm:
            ff_note += f' | vgmstream-cli: OK'
        self._missing_py = missing
        self.var_deps.set('  |  '.join(parts) + '\n' + ff_note)
        if missing:
            self.btn_install_deps.configure(state='normal', text=f'Install Missing ({len(missing)})')
        else:
            self.btn_install_deps.configure(state='disabled', text='Python Packages Ready')

    def _install_missing_deps(self):
        if self._busy or not self._missing_py:
            return
        pkgs = list(self._missing_py)
        self._set_busy(True)
        self.progress['value'] = 0
        self.var_progress.set('Installing Python packages...')
        self._append_log(f'\n$ {sys.executable} -m pip install --upgrade {" ".join(pkgs)}\n')

        def worker():
            try:
                proc = subprocess.Popen(
                    [sys.executable, '-m', 'pip', 'install', '--upgrade', *pkgs],
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    bufsize=1,
                )
                self._proc = proc
                for line in proc.stdout:
                    self._queue.put(('log', line))
                rc = proc.wait()
                self._queue.put(('deps_done', rc))
            except Exception as exc:
                self._queue.put(('log', f'ERROR: {exc}\n'))
                self._queue.put(('deps_done', 1))

        threading.Thread(target=worker, daemon=True).start()

    def _on_x360_changed(self):
        p = self.var_x360.get().strip()
        if p and not self.var_out.get().strip():
            self.var_out.set(detect_default_output_dir(p))

    def _inspect_ps4(self):
        p = self.var_ps4.get().strip()
        if not p:
            self.var_ps4_status.set('Select a PS4 CUSA00743 fPKG (.pkg) or extracted folder')
            return
        if not os.path.exists(p):
            self.var_ps4_status.set('Path does not exist')
            return
        try:
            _rsb, kind, msg = sources.resolve_ps4_source(p, extract_pkg=False)
            self.var_ps4_status.set(f'[{kind}] {msg}')
        except Exception as exc:
            self.var_ps4_status.set(f'Inspect error: {exc}')

    def _browse_x360_dir(self):
        d = filedialog.askdirectory(title='Select Xbox 360 Peggle 2 Game Folder')
        if d:
            self.var_x360.set(d)
            if not self.var_out.get().strip():
                self.var_out.set(d)

    def _browse_x360_file(self):
        f = filedialog.askopenfilename(title='Select Xbox 360 main.rsb or XBLA STFS Package')
        if f:
            self.var_x360.set(f)

    def _browse_ps4_pkg(self):
        f = filedialog.askopenfilename(
            title='Select PS4 CUSA00743 fPKG (.pkg)',
            filetypes=[('PS4 PKG files', '*.pkg'), ('All files', '*.*')],
        )
        if f:
            self.var_ps4.set(f)
            self._inspect_ps4()

    def _browse_ps4_dir(self):
        d = filedialog.askdirectory(title='Select Extracted PS4 CUSA00743 Folder')
        if d:
            self.var_ps4.set(d)
            self._inspect_ps4()

    def _browse_out(self):
        d = filedialog.askdirectory(title='Select Peggle 2 Output Folder (contains game/)')
        if d:
            self.var_out.set(d)

    def _set_busy(self, busy):
        self._busy = busy
        self.btn_run.configure(state='disabled' if busy else 'normal')
        self.btn_cancel.configure(state='normal' if busy else 'disabled')
        if busy:
            self.btn_install_deps.configure(state='disabled')

    def _start_build(self):
        if self._busy:
            return
        x360 = self.var_x360.get().strip()
        ps4 = self.var_ps4.get().strip()
        out = self.var_out.get().strip()
        if not x360 or not ps4 or not out:
            messagebox.showerror('Missing Paths', 'Please set Xbox 360 Source, PS4 CUSA00743 Source, and Install Output Dir.')
            return
        if not self.var_do_mod.get() and not self.var_do_hd.get():
            messagebox.showerror('Nothing Selected', 'Enable at least one component (DLC Mod or 1080p HD Pack).')
            return

        cmd = [
            sys.executable, '-u', os.path.join(SCRIPT_DIR, 'build.py'),
            '--x360', x360,
            '--ps4', ps4,
            '--out', out,
            '--jobs', str(max(1, int(self.var_jobs.get()))),
        ]
        need_tools = False
        if not self.var_do_mod.get():
            cmd.append('--skip-mod')
        elif self.skip_media.get():
            content = [c for c in mm_build.DEFAULT_CONTENT.split(',') if c not in ('videos', 'sound', 'music')]
            cmd.extend(['--content', ','.join(content)])
        elif self.ffmpeg:
            cmd.extend(['--ffmpeg', self.ffmpeg])
        elif os.name == 'nt':
            need_tools = True
        if not self.var_do_hd.get():
            cmd.append('--skip-hd')

        self._set_busy(True)
        self.progress['value'] = 0
        self._cancel_requested = False
        self.var_progress.set('Starting...')
        self._append_log(f'\n$ {" ".join(cmd)}\n')

        def worker():
            try:
                if need_tools:
                    import bootstrap_tools as tools
                    deps = mm_build._check_dependencies()
                    def log(line):
                        self._queue.put(('log', line))
                    if not deps['ffmpeg'][0]:
                        path = tools.install('ffmpeg', 'ffmpeg.exe', tools.FFMPEG, log)
                        if not path:
                            raise RuntimeError('Browse for local ffmpeg.exe or select Skip video/audio transcode.')
                        cmd.extend(['--ffmpeg', str(path)])
                    if not self._cancel_requested and not deps['vgmstream-cli'][0]:
                        tools.install('vgmstream', 'vgmstream-cli.exe', tools.VGMSTREAM, log)
                if self._cancel_requested:
                    self._queue.put(('build_done', 1))
                    return
                proc = subprocess.Popen(
                    cmd,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    bufsize=1,
                )
                self._proc = proc
                for line in proc.stdout:
                    self._queue.put(('log', line))
                rc = proc.wait()
                self._queue.put(('build_done', rc))
            except Exception as exc:
                self._queue.put(('log', f'ERROR: {exc}\n'))
                self._queue.put(('build_done', 1))

        threading.Thread(target=worker, daemon=True).start()

    def _cancel_build(self):
        self._cancel_requested = True
        if self._proc and self._proc.poll() is None:
            self._proc.terminate()
            self._append_log('\n[Cancelled by user]\n')

    def _poll_queue(self):
        try:
            while True:
                kind, payload = self._queue.get_nowait()
                if kind == 'log':
                    self._append_log(payload)
                    m_hd = re.search(r'\[(\d+)/(\d+)\]\s+(\d+)%\s+\|\s+(ETA\s+\d+:\d+)', payload)
                    m_pkg = re.search(r'Extracting main\.rsb from fPKG:\s+(\d+)%', payload)
                    if m_hd:
                        self.progress['value'] = int(m_hd.group(3))
                        self.var_progress.set(f'HD Pack: {m_hd.group(1)}/{m_hd.group(2)} ({m_hd.group(3)}%) | {m_hd.group(4)}')
                    elif m_pkg:
                        self.progress['value'] = int(m_pkg.group(1))
                        self.var_progress.set(f'Unpacking fPKG: {m_pkg.group(1)}%')
                elif kind == 'deps_done':
                    self._proc = None
                    self._set_busy(False)
                    self._refresh_deps()
                    self.var_progress.set('Packages installed' if payload == 0 else 'Package install failed')
                elif kind == 'build_done':
                    self._proc = None
                    self._set_busy(False)
                    self._refresh_deps()
                    if payload == 0:
                        self.progress['value'] = 100
                        self.var_progress.set('Complete! Restart Peggle 2 if running.')
                        messagebox.showinfo(
                            'Installation Complete',
                            f'Magical Masters & HD Pack installed into:\n{self.var_out.get()}\n\nRestart Peggle 2 if already open.',
                        )
                    else:
                        self.var_progress.set(f'Failed (exit {payload})')
        except queue.Empty:
            pass
        self.root.after(100, self._poll_queue)

    def _on_close(self):
        if self._proc and self._proc.poll() is None:
            if not messagebox.askyesno('Build Running', 'Stop the running installer job and close?'):
                return
            self._proc.terminate()
        self.root.destroy()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--x360', default='', help='Pre-filled Xbox 360 game folder/file')
    ap.add_argument('--out', default='', help='Pre-filled output game folder')
    args, _unknown = ap.parse_known_args()

    root = tk.Tk()
    InstallerApp(root, initial_x360=args.x360, initial_out=args.out)
    root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
