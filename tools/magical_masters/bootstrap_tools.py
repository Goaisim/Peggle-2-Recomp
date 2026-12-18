"""Fetch optional Windows media tools without changing PATH or system settings."""
from http.client import HTTPException
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import urllib.request
import zipfile


FFMPEG = (
    'https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip',
    'https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip',
)
VGMSTREAM = (
    'https://github.com/vgmstream/vgmstream-releases/releases/download/nightly/vgmstream-win64.zip',
    'https://github.com/vgmstream/vgmstream/releases/latest/download/vgmstream-win64.zip',
)


def portable_dir():
    launcher = os.getenv('RECOMPLAUNCHER_DATA')
    root = Path(launcher) / 'tools_portable' if launcher else Path(__file__).parent / '.portable'
    root = Path(os.getenv('PEGGLE_PORTABLE_DIR', root))
    try:
        root.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryFile(dir=root):
            return root
    except OSError:
        root = Path(os.environ['LOCALAPPDATA']) / 'Peggle2Recomp' / 'portable'
        root.mkdir(parents=True, exist_ok=True)
        return root


def install(folder, exe, urls, log=print):
    dest = portable_dir() / folder
    target = dest / exe
    if target.is_file():
        return target
    opener = urllib.request.build_opener(urllib.request.ProxyHandler(urllib.request.getproxies()))
    for url in urls:
        try:
            log(f'Downloading {url}\n')
            with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
                archive = Path(tmp) / 'download.zip'
                with opener.open(url, timeout=30) as response, archive.open('wb') as out:
                    shutil.copyfileobj(response, out)
                with zipfile.ZipFile(archive) as z:
                    binary = next((p for p in z.namelist() if Path(p).name == exe), None)
                    if not binary:
                        raise ValueError(f'Missing {exe}')
                    files = [p for p in z.namelist() if folder == 'vgmstream'
                             and Path(p).parent == Path(binary).parent and p.lower().endswith('.dll')]
                    for member in files + [binary]:
                        with z.open(member) as src, (Path(tmp) / Path(member).name).open('wb') as out:
                            shutil.copyfileobj(src, out)
                if folder == 'ffmpeg':
                    subprocess.run([str(Path(tmp) / exe), '-version'], check=True, timeout=15,
                                   stdout=subprocess.DEVNULL)
                dest.mkdir(exist_ok=True)
                for member in files + [binary]:
                    name = Path(member).name
                    (Path(tmp) / name).replace(dest / name)
                return target
        except (OSError, HTTPException, ValueError, zipfile.BadZipFile, subprocess.SubprocessError) as exc:
            log(f'{url}: {type(exc).__name__}: {exc}\n')
    return None


if __name__ == '__main__':
    ffmpeg = install('ffmpeg', 'ffmpeg.exe', FFMPEG)
    if ffmpeg:
        subprocess.run([str(ffmpeg), '-version'], check=True, timeout=15)
    vgm = install('vgmstream', 'vgmstream-cli.exe', VGMSTREAM)
    raise SystemExit(0 if ffmpeg and vgm else 1)
