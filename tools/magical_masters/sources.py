# SPDX-License-Identifier: GPL-3.0-or-later
# STFS extraction, PS4 CUSA00743 package diagnostics, and RSB structure probe for Peggle2Recomp.
"""Source resolution and archive probing for Peggle 2 Magical Masters converter."""

import json
import os
import re
import struct

import fpkg
import rsb as rsblib
import rton

STFS_BLOCK = 0x1000
STFS_MAGICS = (b'LIVE', b'PIRS', b'CON ')
PS4_PKG_MAGIC = b'\x7fCNT'
BS = chr(92)


def is_stfs_file(path):
    """Return True if `path` starts with an Xbox 360 STFS container magic."""
    if not os.path.isfile(path):
        return False
    with open(path, 'rb') as f:
        return f.read(4) in STFS_MAGICS


def _stfs_read_entries(f):
    """Parse an Xbox 360 STFS container and return (entries, off_fn, nxt_fn)."""
    f.seek(0)
    hdr = f.read(STFS_BLOCK)
    if len(hdr) < 0x3A0 or hdr[:4] not in STFS_MAGICS:
        raise ValueError(f'Not a valid STFS container (magic={hdr[:4]!r})')
    header_size = struct.unpack('>I', hdr[0x340:0x344])[0]
    first = ((header_size + 0xFFF) & ~0xFFF) + STFS_BLOCK
    vd = hdr[0x379:0x379 + 0x24]
    sep = vd[2]
    ft_blocks = struct.unpack('<H', vd[3:5])[0]
    ft_start = int.from_bytes(vd[5:8], 'little')
    shift = 0 if (sep & 1) else 1

    def off(n):
        adj = 0
        if n >= 0xAA:
            adj += ((n // 0xAA) + 1) << shift
        if n >= 0x70E4:
            adj += ((n // 0x70E4) + 1) << shift
        return first + (n + adj) * STFS_BLOCK

    def nxt(n):
        t = off(n - (n % 0xAA)) - STFS_BLOCK
        f.seek(t + (n % 0xAA) * 0x18 + 21)
        return int.from_bytes(f.read(3), 'big')

    tbl = bytearray()
    n = ft_start
    for _ in range(ft_blocks):
        f.seek(off(n))
        tbl += f.read(STFS_BLOCK)
        n = nxt(n)

    ents = []
    for i in range(0, len(tbl), 0x40):
        e = tbl[i:i + 0x40]
        ln = e[0x28] & 0x3F
        if ln == 0:
            break
        ents.append(dict(
            name=e[:ln].decode('latin1'),
            cons=bool(e[0x28] & 0x40),
            dir=bool(e[0x28] & 0x80),
            blocks=int.from_bytes(e[0x29:0x2C], 'little'),
            start=int.from_bytes(e[0x2F:0x32], 'little'),
            parent=struct.unpack('>h', e[0x32:0x34])[0],
            size=struct.unpack('>I', e[0x34:0x38])[0],
        ))

    def full_path(idx):
        parts = []
        while idx != -1:
            parts.append(ents[idx]['name'])
            idx = ents[idx]['parent']
        return '/'.join(reversed(parts))

    for i, e in enumerate(ents):
        e['path'] = full_path(i)
    return ents, off, nxt


def list_stfs(pkg_path):
    """Return [(path, size, is_dir)] for an STFS package."""
    with open(pkg_path, 'rb') as f:
        ents, _, _ = _stfs_read_entries(f)
    return [(e['path'], e['size'], e['dir']) for e in ents]


def extract_stfs_file(pkg_path, target_filename, dest_path):
    """Extract `target_filename` (matched case-insensitively by filename) from STFS to `dest_path`."""
    want = target_filename.lower()
    with open(pkg_path, 'rb') as f:
        ents, off, nxt = _stfs_read_entries(f)
        match = next(
            (e for e in ents if not e['dir'] and os.path.basename(e['path']).lower() == want),
            None,
        )
        if match is None:
            raise FileNotFoundError(f'{target_filename} not found inside STFS package: {pkg_path}')
        os.makedirs(os.path.dirname(os.path.abspath(dest_path)), exist_ok=True)
        tmp_path = dest_path + '.tmp'
        n = match['start']
        left = match['size']
        with open(tmp_path, 'wb') as out:
            for _ in range(match['blocks']):
                if left <= 0:
                    break
                f.seek(off(n))
                chunk = f.read(min(STFS_BLOCK, left))
                out.write(chunk)
                left -= len(chunk)
                n = (n + 1) if match['cons'] else nxt(n)
        os.replace(tmp_path, dest_path)
    return match['size']


def _find_rsb_in_dir(root, candidates=()):
    """Find main.rsb inside `root` checking explicit relative paths first, then case-insensitive walk."""
    for rel in candidates:
        cand = os.path.join(root, *rel)
        if os.path.isfile(cand):
            return os.path.abspath(cand)
    root_abs = os.path.abspath(root)
    base_depth = root_abs.rstrip(os.sep).count(os.sep)
    for cur, dirs, files in os.walk(root_abs):
        depth = cur.rstrip(os.sep).count(os.sep) - base_depth
        if depth > 3:
            dirs[:] = []
            continue
        for fn in files:
            if fn.lower() == 'main.rsb':
                return os.path.join(cur, fn)
    return None


def inspect_ps4_pkg(pkg_path):
    """Inspect a PS4 .pkg container and classify entitlement DLC vs fPKG vs retail PKG."""
    size = os.path.getsize(pkg_path)
    with open(pkg_path, 'rb') as f:
        head = f.read(0x4A0)
    if len(head) < 0x80 or head[:4] != PS4_PKG_MAGIC:
        return {
            'is_pkg': False,
            'is_fpkg': False,
            'error': f'File does not start with PS4 PKG magic (\\x7fCNT): {pkg_path}',
        }
    try:
        meta = fpkg.parse_pkg_header(open(pkg_path, 'rb'))
    except Exception:
        meta = None

    m = re.search(rb'([A-Z]{2}\d{4}-([A-Z]{4}\d{5})_\d{2}-[A-Za-z0-9_]+)', head[:0x200])
    content_id = (meta['content_id'] if meta and meta['content_id'] else (
        m.group(1).decode('ascii', errors='replace') if m else ''))
    title_id = (meta['title_id'] if meta and meta['title_id'] else (
        m.group(2).decode('ascii', errors='replace') if m else ''))
    is_entitlement_dlc = size < 50 * 1024 * 1024
    pfs_offset = meta['pfs_offset'] if meta else (struct.unpack_from('>Q', head, 0x410)[0] if len(head) >= 0x420 else 0)
    pfs_size = meta['pfs_size'] if meta else (struct.unpack_from('>Q', head, 0x418)[0] if len(head) >= 0x420 else 0)
    is_fpkg = bool(meta and meta['is_fpkg']) and not is_entitlement_dlc

    if is_entitlement_dlc:
        msg = (
            f'PS4 PKG appears to be an entitlement-only DLC package ({size / (1024 * 1024):.2f} MB, '
            f'content_id={content_id or "unknown"}). All Magical Masters assets live inside the base '
            f'CUSA00743 package (game_data/main.rsb, ~2.31 GB).'
        )
    elif is_fpkg:
        msg = (
            f'PS4 fPKG ready (all-zero passcode verified, content_id={content_id or "unknown"}, '
            f'size={size / (1024 ** 3):.2f} GB, pfs_offset=0x{pfs_offset:x}, pfs_size={pfs_size}); '
            f'can extract game_data/main.rsb directly without external tools.'
        )
    else:
        msg = (
            f'Retail-encrypted PS4 .pkg detected (content_id={content_id or "unknown"}, '
            f'size={size / (1024 ** 3):.2f} GB, pfs_offset=0x{pfs_offset:x}, pfs_size={pfs_size}). '
            f'Retail Sony PKG/PFS keys are never shipped; provide a fake-signed fPKG (0000...0000 passcode) '
            f'or an extracted CUSA00743 folder / game_data/main.rsb.'
        )
    return {
        'is_pkg': True,
        'is_fpkg': is_fpkg,
        'content_id': content_id,
        'title_id': title_id,
        'size': size,
        'is_entitlement_dlc': is_entitlement_dlc,
        'pfs_offset': pfs_offset,
        'pfs_size': pfs_size,
        'error': msg,
        'message': msg,
    }


def resolve_x360_source(path, work_dir=None, extract_stfs=True):
    """Resolve an Xbox 360 directory, main.rsb, or STFS container.
    Returns (rsb_path_or_None, kind, status_message)."""
    if not path:
        return None, 'missing', 'No --x360 path supplied'
    if os.path.isdir(path):
        found = _find_rsb_in_dir(path, [('main.rsb',)])
        if found:
            return found, 'dir', f'Found Xbox 360 main.rsb at {found}'
        # Also look for STFS package inside directory (XBLA layout)
        for cur, _, files in os.walk(path):
            for fn in sorted(files):
                fp = os.path.join(cur, fn)
                if os.path.getsize(fp) > 100 * 1024 * 1024 and is_stfs_file(fp):
                    path = fp
                    break
            if os.path.isfile(path):
                break
        if os.path.isdir(path):
            return None, 'missing', f'No main.rsb or STFS XBLA package found under {path}'

    if os.path.isfile(path):
        with open(path, 'rb') as f:
            magic = f.read(4)
        if magic in (b'rsb1', b'1bsr'):
            return os.path.abspath(path), 'rsb', f'Using RSB file {os.path.abspath(path)}'
        if magic in STFS_MAGICS:
            entries = list_stfs(path)
            has_rsb = any(os.path.basename(p).lower() == 'main.rsb' and not is_dir for p, _, is_dir in entries)
            if not has_rsb:
                return None, 'stfs_invalid', f'STFS container {path} does not contain main.rsb'
            if not extract_stfs:
                rsb_sz = next(sz for p, sz, is_d in entries if not is_d and os.path.basename(p).lower() == 'main.rsb')
                return path, 'stfs_dryrun', f'STFS container OK ({path}); contains main.rsb ({rsb_sz:,} bytes)'
            assert work_dir is not None
            dest = os.path.join(work_dir, 'x360_stfs', 'main.rsb')
            sz = extract_stfs_file(path, 'main.rsb', dest)
            return dest, 'stfs', f'Extracted main.rsb ({sz:,} bytes) non-destructively to {dest}'
        return None, 'invalid', f'Unrecognized Xbox 360 input file (magic={magic!r}): {path}'
    return None, 'missing', f'Xbox 360 path does not exist: {path}'


def _resolve_ps4_pkg(pkg_path, work_dir=None, extract_pkg=False):
    pkg_info = inspect_ps4_pkg(pkg_path)
    if not extract_pkg:
        kind = 'fpkg_dryrun' if pkg_info.get('is_fpkg') else 'pkg'
        return None, kind, pkg_info['error']
    if pkg_info.get('is_entitlement_dlc') or not pkg_info.get('is_fpkg'):
        return None, 'pkg', pkg_info['error']
    assert work_dir is not None
    dest = os.path.join(work_dir, 'ps4_fpkg', 'main.rsb')
    last_pct = [-1]

    def _on_progress(done, total):
        if total <= 0:
            return
        pct = int((done * 100) / total)
        if pct >= last_pct[0] + 10 or done == total:
            last_pct[0] = pct
            print(f'[ps4]  Extracting main.rsb from fPKG: {pct}% ({done >> 20}/{total >> 20} MiB)', flush=True)

    try:
        sz = fpkg.extract_main_rsb_from_fpkg(pkg_path, dest, progress_cb=_on_progress)
    except Exception as exc:
        return None, 'pkg_error', f'Failed to extract fPKG ({pkg_path}): {exc}'
    return dest, 'fpkg', f'Extracted PS4 main.rsb ({sz:,} bytes) directly from fPKG -> {dest}'


def resolve_ps4_source(path, work_dir=None, extract_pkg=False):
    """Resolve a PS4 CUSA00743 extracted directory, main.rsb, or fPKG (.pkg)."""
    if not path:
        return None, 'missing', 'No --ps4 path supplied'
    if os.path.isdir(path):
        found = _find_rsb_in_dir(
            path,
            [('main.rsb',), ('game_data', 'main.rsb'), ('Image0', 'game_data', 'main.rsb')],
        )
        if found:
            return found, 'dir', f'Found archive at {found}'
        pkgs = sorted(
            (os.path.join(path, fn) for fn in os.listdir(path) if fn.lower().endswith('.pkg')),
            key=lambda p: os.path.getsize(p),
            reverse=True,
        )
        if pkgs:
            return _resolve_ps4_pkg(pkgs[0], work_dir=work_dir, extract_pkg=extract_pkg)
        return None, 'missing', f'No main.rsb found under {path} (expected game_data/main.rsb or main.rsb)'

    if os.path.isfile(path):
        with open(path, 'rb') as f:
            magic = f.read(4)
        if magic in (b'1bsr', b'rsb1'):
            return os.path.abspath(path), 'rsb', f'Using RSB file {os.path.abspath(path)}'
        if magic == PS4_PKG_MAGIC or path.lower().endswith('.pkg'):
            return _resolve_ps4_pkg(path, work_dir=work_dir, extract_pkg=extract_pkg)
        return None, 'invalid', f'Unrecognized PS4 input file (magic={magic!r}): {path}'
    return None, 'missing', f'PS4 path does not exist: {path}'


def probe_rsb(path):
    """Inspect any PopCap RSB v4 archive (Xbox 360, PS4 CUSA00743, or Xbox One) and classify structure."""
    if os.path.isdir(path):
        found = _find_rsb_in_dir(path, [('main.rsb',), ('game_data', 'main.rsb'), ('Image0', 'game_data', 'main.rsb')])
        if not found:
            raise FileNotFoundError(f'No main.rsb found in directory: {path}')
        path = found
    with open(path, 'rb') as f:
        magic = f.read(4)
    with rsblib.Rsb(path) as r:
        manifest, rton_ver = rton.decode(r.read('__MANIFESTGROUP__', 'PROPERTIES' + BS + 'RESOURCES.RTON'))
        res_tags = sorted({g['res'].s for g in manifest['groups'] if 'res' in g})
        ptx_formats = sorted({(fmt, w > 0 and h > 0) for w, h, _pitch, fmt in r.ptx})

        masters = {}
        try:
            masters_raw = r.read('Init_Common', 'PROPERTIES' + BS + 'MASTERS.JSON')
            masters = json.loads(masters_raw.decode('utf-8-sig'))
        except Exception:
            pass

        codecs = set()
        for g in r.rsgs:
            sel = [(nm, e) for nm, e in r.packet_files(g) if e['type'] == 0 and nm.upper().endswith('.BNK')]
            if not sel:
                continue
            part = r.part(g, 0)
            for _nm, e in sel[:3]:
                data = part[e['offset']:e['offset'] + e['size']]
                pos = 0
                while pos != -1 and len(codecs) < 6:
                    pos = data.find(b'fmt ', pos)
                    if pos == -1 or pos + 16 > len(data):
                        break
                    end_tag = '<' if data[max(0, pos - 24):pos].find(b'RIFF') != -1 else r.E
                    tag = struct.unpack_from(end_tag + 'H', data, pos + 8)[0]
                    codecs.add(f'0x{tag:04X}')
                    pos += 8
            if len(codecs) >= 4:
                break

        has_fairy = 'Fairy' in masters
        has_jimmy = 'Jimmy' in masters
        has_1080 = '1080' in res_tags
        has_720 = '720' in res_tags

        incompat = []
        if r.E != '<':
            incompat.append('big-endian archive (expected little-endian 1bsr for PS4/modern DLC source)')
        if not has_1080:
            incompat.append(f'manifest res tags {res_tags} do not include "1080"')
        if not (has_fairy and has_jimmy):
            incompat.append(f'MASTERS.JSON keys {list(masters)} lack both Fairy and Jimmy')
        if (5, True) not in ptx_formats:
            incompat.append(f'PTX formats {ptx_formats} lack BC3 fmt=5')
        if '0xFFFC' not in codecs:
            incompat.append(f'Wwise banks use codecs {sorted(codecs)} instead of PS4 ATRAC9 (0xFFFC)')

        if r.E == '>' and has_720 and not has_1080:
            guess = 'xbox360_base'
        elif not incompat:
            guess = 'ps4_cusa00743_compatible'
        else:
            guess = 'xbox_one_or_other_incompatible'

        return {
            'path': os.path.abspath(path),
            'size_bytes': os.path.getsize(path),
            'magic': magic.decode('latin1'),
            'endianness': 'big' if r.E == '>' else 'little',
            'version': r.h['version'],
            'rton_version': rton_ver,
            'files': len(r.file_list),
            'packets': len(r.rsgs),
            'composites': len(r.composites),
            'ptx_count': len(r.ptx),
            'res_tags': res_tags,
            'masters': list(masters.keys()),
            'has_fairy': has_fairy,
            'has_jimmy': has_jimmy,
            'ptx_formats': [f'fmt={fmt}' for fmt, _ in ptx_formats],
            'wwise_fmt_tags_sampled': sorted(codecs),
            'platform_guess': guess,
            'compatible_as_ps4_source': len(incompat) == 0,
            'differences_from_ps4_cusa00743': incompat,
        }
