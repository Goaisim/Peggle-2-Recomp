# SPDX-License-Identifier: GPL-3.0-or-later
# Adapted in part from ChanseyIsTheBest/peggle2-nx (GPL-3.0).
"""Non-destructive Magical Masters asset-pack & 1080p HD pack builder for Peggle2Recomp."""

import argparse
import hashlib
import importlib
import json
import os
import shutil
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import at9
import fpkg
import selftest
import sources

DEFAULT_CONTENT = 'costumes,jimmy,windy,levels,strings,multiplayer,select,videos,sound,music'


def _sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        while True:
            b = f.read(1 << 22)
            if not b:
                return h.hexdigest().upper()
            h.update(b)


def _check_dependencies(ffmpeg_override=None):
    mods = {}
    for label, mod_name in (
        ('Pillow', 'PIL.Image'),
        ('numpy', 'numpy'),
        ('lz4', 'lz4.block'),
        ('xxhash', 'xxhash'),
    ):
        try:
            importlib.import_module(mod_name)
            mods[label] = (True, 'OK')
        except Exception as e:
            mods[label] = (False, f'MISSING ({e})')
    has_aes = fpkg.has_xts_crypto_backend()
    try:
        importlib.import_module('cryptography.hazmat.primitives.ciphers')
        mods['cryptography'] = (True, 'OK (PS4 fPKG ready)')
    except Exception as e:
        mods['cryptography'] = (
            has_aes,
            'OK via pycryptodome (cryptography recommended)' if has_aes else f'MISSING ({e}; required for direct fPKG extraction)',
        )
    ffmpeg_path = at9.find_ffmpeg(ffmpeg_override)
    vgm_path = shutil.which('vgmstream-cli')
    mods['ffmpeg'] = (ffmpeg_path is not None, ffmpeg_path or 'MISSING (required for --content sound,music ATRAC9->PCM)')
    if vgm_path:
        mods['vgmstream-cli'] = (True, vgm_path)
    return mods


def cmd_check(args):
    """Dry-run validation of Python packages, ffmpeg, and optional --x360 / --ps4 sources without writing."""
    print(f'Python: {sys.version.split()[0]} ({sys.platform})')
    deps = _check_dependencies(args.ffmpeg)
    missing_py = []
    for name, (ok, msg) in deps.items():
        print(f'  {name:<14}: {msg}')
        if not ok and name not in ('ffmpeg', 'vgmstream-cli'):
            missing_py.append('pillow' if name == 'Pillow' else name)

    print('\nSource inspection (dry-run, non-destructive):')
    if args.x360:
        x_path, x_kind, x_msg = sources.resolve_x360_source(args.x360, extract_stfs=False)
        print(f'  --x360  : [{x_kind}] {x_msg}')
        if x_path and x_kind in ('dir', 'rsb'):
            pr = sources.probe_rsb(x_path)
            print(f'            magic={pr["magic"]} endian={pr["endianness"]} packets={pr["packets"]} '
                  f'ptx={pr["ptx_count"]} res={pr["res_tags"]} guess={pr["platform_guess"]}')
    else:
        print('  --x360  : not supplied (pass folder containing main.rsb, main.rsb, or STFS container)')

    if args.ps4:
        p_path, p_kind, p_msg = sources.resolve_ps4_source(args.ps4)
        print(f'  --ps4   : [{p_kind}] {p_msg}')
        if p_path:
            pr = sources.probe_rsb(p_path)
            print(f'            magic={pr["magic"]} endian={pr["endianness"]} packets={pr["packets"]} '
                  f'ptx={pr["ptx_count"]} res={pr["res_tags"]} guess={pr["platform_guess"]} '
                  f'ps4_compat={pr["compatible_as_ps4_source"]}')
            if pr['differences_from_ps4_cusa00743']:
                print(f'            differences: {"; ".join(pr["differences_from_ps4_cusa00743"])}')
    else:
        print('  --ps4   : not supplied (pass CUSA00743 extracted dir, game_data/main.rsb, or .pkg to inspect)')

    out_root = os.path.abspath(args.out)
    print('\nPlanned non-destructive output layout:')
    print(f'  Mod overlay : {os.path.join(out_root, "mods", "magical_masters", "main.rsb")}')
    print(f'  HD textures : {os.path.join(out_root, "hd_textures", "peggle2_hd.pack")}')

    if missing_py:
        print(f'\nInstall missing Python packages with:\n  python -m pip install {" ".join(missing_py)}')
    if not deps['ffmpeg'][0]:
        print('Install ffmpeg (or pass --ffmpeg <path> / set FFMPEG=<path>) for sound & music ATRAC9 conversion.')
    print('\nExample full build command:')
    print(f'  python {os.path.relpath(__file__)} --x360 "<path_to_360_or_stfs>" --ps4 "<path_to_cusa00743_dir>" --out "{args.out}"')
    return 0


def cmd_probe(path):
    """Inspect any .rsb / directory (Xbox 360, PS4 CUSA00743, or Xbox One) and print JSON summary."""
    report = sources.probe_rsb(path)
    print(json.dumps(report, indent=2))
    return 0


def cmd_build(args):
    deps = _check_dependencies(args.ffmpeg)
    content_items = [c.strip() for c in args.content.split(',') if c.strip()]
    need_py = ['Pillow', 'numpy']
    if not args.skip_hd:
        need_py += ['lz4', 'xxhash']
    missing_py = [k for k in need_py if not deps[k][0]]
    if missing_py:
        print(f'ERROR: Missing required Python package(s): {", ".join(missing_py)}', file=sys.stderr)
        print('Run --check for install instructions.', file=sys.stderr)
        return 2
    if not args.skip_mod and any(c in content_items for c in ('sound', 'music')):
        if not deps['ffmpeg'][0]:
            print('ERROR: ffmpeg is required when converting PS4 ATRAC9 sound/music (--content sound,music).', file=sys.stderr)
            return 2
        at9.FFMPEG = deps['ffmpeg'][1]

    out_root = os.path.abspath(args.out)
    cache_dir = os.path.join(out_root, '_cache')
    mod_dir = os.path.join(out_root, 'mods', 'magical_masters')
    mod_rsb = os.path.join(mod_dir, 'main.rsb')
    hd_dir = os.path.join(out_root, 'hd_textures')
    os.makedirs(cache_dir, exist_ok=True)

    x_rsb, x_kind, x_msg = sources.resolve_x360_source(args.x360, work_dir=cache_dir, extract_stfs=True)
    print(f'[x360] {x_msg}')
    if not x_rsb:
        return 2
    p_rsb, p_kind, p_msg = sources.resolve_ps4_source(args.ps4, work_dir=cache_dir, extract_pkg=True)
    print(f'[ps4]  {p_msg}')
    if not p_rsb:
        return 2

    ps4_probe = sources.probe_rsb(p_rsb)
    if not ps4_probe['compatible_as_ps4_source']:
        print('WARNING: --ps4 source does not match expected PS4 CUSA00743 layout:', file=sys.stderr)
        for note in ps4_probe['differences_from_ps4_cusa00743']:
            print(f'  - {note}', file=sys.stderr)
        if not args.allow_unverified_source:
            print('Aborting (PS4 CUSA00743 is required, or inspect with --probe).', file=sys.stderr)
            return 2

    t0 = time.time()
    hd_base_x360 = x_rsb
    if not args.skip_mod:
        import build_mod
        import music
        import sound

        os.makedirs(mod_dir, exist_ok=True)
        mod_args = argparse.Namespace(
            x360=x_rsb,
            ps4=p_rsb,
            out=mod_rsb,
            content=args.content,
            cache=cache_dir,
            previews=None,
            test_unlock_all=False,
            test_first_costume='',
            test_area_power='',
        )
        mod = build_mod.Mod(mod_args)
        if 'sound' in content_items:
            build_mod.NEW_MASTERS['Jimmy']['soundResGroup'] = 'JimmySounds'
            mod.area_sound_groups = {'PurplePegs': 'fairyarea_common', 'MultiBall': 'desert_common'}
        if 'costumes' in content_items:
            mod.costumes()
        if 'windy' in content_items:
            mod.master('Fairy')
        if 'jimmy' in content_items:
            mod.master('Jimmy')
        if 'levels' in content_items:
            mod.levels()
        if 'strings' in content_items:
            mod.strings()
        if 'multiplayer' in content_items:
            mod.multiplayer()
        if 'select' in content_items:
            mod.select()
        if 'videos' in content_items:
            mod.videos()
        if 'sound' in content_items:
            sound.add(mod)
        if 'music' in content_items:
            music.add(mod)
        mod.unlocks(content_items)
        mod.write()
        hd_base_x360 = mod_rsb

        manifest_meta = {
            'format': 'peggle2recomp-magical-masters-overlay',
            'version': 1,
            'x360_source_kind': x_kind,
            'x360_source_sha256': _sha256(x_rsb),
            'ps4_source_probe': {k: ps4_probe[k] for k in ('magic', 'endianness', 'packets', 'ptx_count', 'has_fairy', 'has_jimmy')},
            'content': content_items,
            'output_rsb': 'main.rsb',
            'output_sha256': _sha256(mod_rsb),
            'output_bytes': os.path.getsize(mod_rsb),
            'log': mod.log,
        }
        with open(os.path.join(mod_dir, 'manifest.json'), 'w', encoding='utf-8') as f:
            json.dump(manifest_meta, f, indent=2)

    if not args.skip_hd:
        import build_hd_pack
        os.makedirs(hd_dir, exist_ok=True)
        prev_argv = sys.argv
        try:
            sys.argv = [
                'build_hd_pack.py',
                '--x360', hd_base_x360,
                '--ps4', p_rsb,
                '--out', hd_dir,
                '--jobs', str(args.jobs),
            ]
            build_hd_pack.main()
        finally:
            sys.argv = prev_argv

    print(f'\nDone in {time.time() - t0:.1f}s -> {out_root}')
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--x360', default='', help='Xbox 360 game folder, main.rsb, or XBLA STFS container')
    ap.add_argument('--ps4', default='', help='PS4 CUSA00743 fPKG (.pkg), extracted folder, or main.rsb')
    ap.add_argument('--out', default=os.path.join('out', 'magical_masters'),
                    help='Non-destructive output directory (default: out/magical_masters)')
    ap.add_argument('--content', default=DEFAULT_CONTENT, help='Comma-separated content modules')
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 1) - 1),
                    help='Worker count for HD pack')
    ap.add_argument('--ffmpeg', default='', help='Optional explicit path to ffmpeg binary')
    ap.add_argument('--skip-mod', action='store_true', help='Skip mods/magical_masters/main.rsb build')
    ap.add_argument('--skip-hd', action='store_true', help='Skip hd_textures/peggle2_hd.pack build')
    ap.add_argument('--allow-unverified-source', action='store_true',
                    help='Allow proceeding even if --ps4 probe warns of non-CUSA00743 layout')
    ap.add_argument('--probe', default='', help='Inspect a .rsb or directory (X360 / PS4 / Xbox One) and exit')
    ap.add_argument('--check', action='store_true', help='Dry-run dependency & source check (writes nothing)')
    ap.add_argument('--selftest', action='store_true', help='Run converter self-test suite')
    args = ap.parse_args()

    if args.selftest:
        x_rsb = None
        if args.x360:
            x_rsb, _k, msg = sources.resolve_x360_source(args.x360, extract_stfs=False)
            print(f'[selftest] {msg}')
        return 0 if selftest.run_selftest(x_rsb if (x_rsb and os.path.isfile(x_rsb) and not sources.is_stfs_file(x_rsb)) else None) else 1
    if args.probe:
        return cmd_probe(args.probe)
    if args.check:
        return cmd_check(args)
    if not args.x360 or not args.ps4:
        ap.error('--x360 and --ps4 are required unless using --check, --probe, or --selftest')
    return cmd_build(args)


if __name__ == '__main__':
    sys.exit(main())
