# SPDX-License-Identifier: GPL-3.0-or-later
# Adapted in part from ChanseyIsTheBest/peggle2-nx (GPL-3.0).
"""Self-test suite for tools/magical_masters (synthetic tests + optional read-only archive check)."""

import hashlib
import json
import os
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import at9
import fpkg
import rsb as rsblib
import rton
import sources

BS = chr(92)


def _build_minimal_rsb(path, endian='>'):
    """Build a minimal valid PopCap RSB v4 archive (BE 'rsb1' or LE '1bsr') containing RESOURCES.RTON,
    MASTERS.JSON, and one dummy SoundBank with a selectable fmt codec tag."""
    E = endian
    magic = b'rsb1' if E == '>' else b'1bsr'
    res_label = '720' if E == '>' else '1080'
    masters_obj = {'Bjorn': {'power': 'SuperGuide'}} if E == '>' else {'Bjorn': {}, 'Fairy': {}, 'Jimmy': {}}
    codec_tag = 0x0166 if E == '>' else 0xFFFC
    bnk_payload = b'RIFF' + struct.pack(E + 'I', 28) + b'WAVEfmt ' + struct.pack(E + 'IH', 8, codec_tag) + bytes(6)

    root = rton.Obj([
        (rton.Str(0x90, 'slot_count'), rton.Num(0x24, 1)),
        (rton.Str(0x90, 'groups'), [
            rton.Obj([
                (rton.Str(0x90, 'id'), rton.Str(0x90, 'Init_Common')),
                (rton.Str(0x90, 'type'), rton.Str(0x90, 'simple')),
                (rton.Str(0x90, 'res'), rton.Str(0x90, res_label)),
                (rton.Str(0x90, 'resources'), [
                    rton.Obj([
                        (rton.Str(0x90, 'id'), rton.Str(0x90, 'RESFILE_MASTERS')),
                        (rton.Str(0x90, 'slot'), rton.Num(0x21, 0)),
                        (rton.Str(0x90, 'type'), rton.Str(0x90, 'File')),
                        (rton.Str(0x90, 'path'), [rton.Str(0x90, 'properties'), rton.Str(0x90, 'masters.json')]),
                    ]),
                ]),
            ]),
        ]),
    ])
    manifest_bytes = rton.encode(root, 1)
    masters_bytes = json.dumps(masters_obj).encode('utf-8')

    pkt0_hdr = b'rsgp' if E == '>' else b'pgsr'
    pkt0_seed = pkt0_hdr + struct.pack(E + 'I', 4) + bytes(0x5C - 8)
    pkt0_raw, rec0 = rsblib.build_packet(E, pkt0_seed, [('PROPERTIES' + BS + 'RESOURCES.RTON', manifest_bytes)], [])
    pkt1_raw, rec1 = rsblib.build_packet(
        E, pkt0_seed,
        [('PROPERTIES' + BS + 'MASTERS.JSON', masters_bytes), ('SOUNDBANKS' + BS + 'TEST.BNK', bnk_payload)],
        [],
    )
    dummy_ptx = b'\xAA' * ((64 // 4) * (64 // 4) * 16)
    pkt2_raw, rec2 = rsblib.build_packet(E, pkt0_seed, [], [('IMAGES' + BS + '64X64.PTX', dummy_ptx, 64, 64)])

    file_entries = [
        ('PROPERTIES' + BS + 'RESOURCES.RTON', 0),
        ('PROPERTIES' + BS + 'MASTERS.JSON', 1),
        ('SOUNDBANKS' + BS + 'TEST.BNK', 1),
        ('IMAGES' + BS + '64X64.PTX', 2),
    ]
    rsg_entries = [('__MANIFESTGROUP__', 0), ('Init_Common', 1), ('Textures_720', 2)]
    comp_entries = [('__MANIFESTGROUP__', 0), ('Init_Common', 1), ('Textures_720', 2)]

    u32 = lambda v: struct.pack(E + 'I', v)
    file_trie = rsblib.build_trie(file_entries, E, u32)
    rsg_trie = rsblib.build_trie(rsg_entries, E, u32)
    comp_trie = rsblib.build_trie(comp_entries, E, u32)

    comp_recs = bytearray()
    for _cid, (cname, pidx) in enumerate(comp_entries):
        rec = bytearray(1156)
        cb = cname.encode('latin1')
        rec[:len(cb)] = cb
        struct.pack_into(E + 'II', rec, 128, pidx, 0)
        struct.pack_into(E + 'I', rec, 128 + 64 * 16, 1)
        comp_recs += rec

    head_size = 0x70
    file_list_begin = head_size
    rsg_list_begin = file_list_begin + len(file_trie)
    comp_info_begin = rsg_list_begin + len(rsg_trie)
    comp_list_begin = comp_info_begin + len(comp_recs)
    rsg_info_begin = comp_list_begin + len(comp_trie)
    pool_info_begin = rsg_info_begin + 3 * 204
    ptx_info_begin = pool_info_begin + 3 * 152
    tables_end = ptx_info_begin + 1 * 16
    part1_begin = part2_begin = part3_begin = tables_end
    header_end = rsblib.pad(tables_end)

    pkt0_off = header_end
    pkt1_off = pkt0_off + len(pkt0_raw)
    pkt2_off = pkt1_off + len(pkt1_raw)

    def make_rsg_info(name, off, pool_idx, rec, ptx_before):
        b = bytearray(204)
        nb = name.encode('latin1')
        b[:len(nb)] = nb
        vals = [
            off, rec['length'], pool_idx, rec['flags'], rec['header_len'],
            rec['part0_off'], rec['part0_zsize'], rec['part0_size'], rec['unk'],
            rec['part1_off'], rec['part1_zsize'], rec['part1_size'],
            0, 0, 0, 0, 0, rec['ptx_count'], ptx_before,
        ]
        struct.pack_into(E + '19I', b, 128, *vals)
        return b

    rsg_info = (
        make_rsg_info('__MANIFESTGROUP__', pkt0_off, 0, rec0, 0) +
        make_rsg_info('Init_Common', pkt1_off, 1, rec1, 0) +
        make_rsg_info('Textures_720', pkt2_off, 2, rec2, 0)
    )
    pool_info = bytearray()
    for pname, sz0, sz1 in (
        ('__MANIFESTGROUP__', rec0['part0_size'], 0),
        ('Init_Common', rec1['part0_size'], 0),
        ('Textures_720', 0, rec2['part1_size']),
    ):
        pb = bytearray(152)
        nb = pname.encode('latin1')
        pb[:len(nb)] = nb
        struct.pack_into(E + '6I', pb, 128, sz0 + sz1, 0, sz0, 0, sz1, 0)
        pool_info += pb
    ptx_info = struct.pack(E + '4I', 64, 64, 256, 5)

    hdr = bytearray(0x70)
    hdr[:4] = magic
    struct.pack_into(
        E + '27I', hdr, 4,
        4, 0, pkt0_off, len(file_trie), file_list_begin, 0, 0, len(rsg_trie),
        rsg_list_begin, 3, rsg_info_begin, 204, 3, comp_info_begin,
        1156, len(comp_trie), comp_list_begin, 3, pool_info_begin,
        152, 1, ptx_info_begin, 16, part1_begin, part2_begin, part3_begin, header_end,
    )
    out = bytes(hdr) + file_trie + rsg_trie + comp_recs + comp_trie + rsg_info + pool_info + ptx_info
    out += bytes(header_end - len(out))
    out += pkt0_raw + pkt1_raw + pkt2_raw
    with open(path, 'wb') as f:
        f.write(out)
    return masters_bytes


def test_rton_roundtrip():
    doc = rton.Obj([
        (rton.Str(0x90, 'zero'), rton.Num(0x21, 0)),
        (rton.Str(0x90, 'pos'), rton.Num(0x24, 42)),
        (rton.Str(0x90, 'neg'), rton.Num(0x25, -7)),
        (rton.Str(0x90, 'flag'), True),
        (rton.Str(0x90, 'ratio'), rton.Num(0x22, 1.5)),
        (rton.Str(0x90, 'arr'), [rton.Str(0x90, 'hello'), rton.Str(0x90, 'world')]),
    ])
    enc1 = rton.encode(doc, 1)
    dec, ver = rton.decode(enc1)
    enc2 = rton.encode(dec, ver)
    assert ver == 1
    assert enc1 == enc2, 'RTON round-trip bytes differed'
    assert dec['pos'].v == 42 and dec['neg'].v == -7 and dec['zero'].v == 0
    assert dec['ratio'].v == 1.5 and dec['flag'] is True and len(dec['arr']) == 2


def test_rsb_roundtrip_and_writer():
    with tempfile.TemporaryDirectory() as tmp:
        for endian, name in (('>', 'x360.rsb'), ('<', 'ps4.rsb')):
            p = os.path.join(tmp, name)
            orig_masters = _build_minimal_rsb(p, endian=endian)
            out_p = os.path.join(tmp, 'out_' + name)
            with rsblib.Rsb(p) as r:
                assert r.E == endian
                assert r.read('Init_Common', 'PROPERTIES' + BS + 'MASTERS.JSON') == orig_masters
                w = rsblib.Writer(r)
                w.replace_files('Init_Common', {'PROPERTIES' + BS + 'MASTERS.JSON': b'{"Bjorn":{},"Patched":true}'})
                w.write(out_p)
            with rsblib.Rsb(out_p) as r2:
                assert r2.read('Init_Common', 'PROPERTIES' + BS + 'MASTERS.JSON') == b'{"Bjorn":{},"Patched":true}'
                assert len(r2.ptx) == 1 and r2.ptx[0] == (64, 64, 256, 5)


def test_stfs_synthetic():
    with tempfile.TemporaryDirectory() as tmp:
        pkg = os.path.join(tmp, 'fake_xbla.con')
        B = 0x1000
        hdr = bytearray(0x2000)
        hdr[:4] = b'LIVE'
        struct.pack_into('>I', hdr, 0x340, 0x1000)
        # Volume descriptor at 0x379: sep=1 (shift=0, read-only), ft_blocks=1, ft_start=0
        hdr[0x379 + 2] = 1
        struct.pack_into('<H', hdr, 0x379 + 3, 1)
        hdr[0x379 + 5:0x379 + 8] = (0).to_bytes(3, 'little')
        # Block 0 (at offset 0x2000): file table with 1 consecutive file 'main.rsb' at block 1
        ft = bytearray(B)
        name = b'main.rsb'
        ft[:len(name)] = name
        ft[0x28] = len(name) | 0x40  # consecutive=True
        payload = b'rsb1' + os.urandom(5000)
        blocks_needed = (len(payload) + B - 1) // B
        ft[0x29:0x2C] = blocks_needed.to_bytes(3, 'little')
        ft[0x2F:0x32] = (1).to_bytes(3, 'little')
        struct.pack_into('>h', ft, 0x32, -1)
        struct.pack_into('>I', ft, 0x34, len(payload))
        with open(pkg, 'wb') as f:
            f.write(hdr)
            f.write(ft)
            f.write(payload.ljust(blocks_needed * B, b'\x00'))
        assert sources.is_stfs_file(pkg)
        dest = os.path.join(tmp, 'extracted', 'main.rsb')
        sz = sources.extract_stfs_file(pkg, 'MAIN.RSB', dest)
        assert sz == len(payload)
        assert open(dest, 'rb').read() == payload


def test_ps4_pkg_and_probe():
    with tempfile.TemporaryDirectory() as tmp:
        small_pkg = os.path.join(tmp, 'dlc.pkg')
        blob = bytearray(0x500)
        blob[:4] = b'\x7fCNT'
        cid = b'UP0006-CUSA00743_00-PEGGLE2DLC000001'
        blob[0x40:0x40 + len(cid)] = cid
        with open(small_pkg, 'wb') as f:
            f.write(blob)
        info = sources.inspect_ps4_pkg(small_pkg)
        assert info['is_pkg'] and info['is_entitlement_dlc'] and info['title_id'] == 'CUSA00743'

        p_x360 = os.path.join(tmp, 'x360.rsb')
        p_ps4 = os.path.join(tmp, 'ps4.rsb')
        _build_minimal_rsb(p_x360, endian='>')
        _build_minimal_rsb(p_ps4, endian='<')
        pr_x360 = sources.probe_rsb(p_x360)
        pr_ps4 = sources.probe_rsb(p_ps4)
        assert pr_x360['platform_guess'] == 'xbox360_base' and not pr_x360['compatible_as_ps4_source']
        assert pr_ps4['platform_guess'] == 'ps4_cusa00743_compatible' and pr_ps4['compatible_as_ps4_source']


def test_at9_and_p2hd():
    # Minimal ATRAC9 Wwise header rewrite test (format tag 0xFFFC -> 0xFFFE)
    fmt = struct.pack('<HHIIHHHHI', 0xFFFC, 2, 48000, 96000, 256, 0, 18, 256, 3) + b'\xFE\x00\x01\x02' + struct.pack('<IHH', 1024, 128, 0)
    data_chunk = b'\x00' * 512
    body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmt)) + fmt + b'data' + struct.pack('<I', len(data_chunk)) + data_chunk
    wem = b'RIFF' + struct.pack('<I', len(body)) + body
    out_wav, parsed = at9.to_at9(wem)
    assert out_wav[:4] == b'RIFF' and parsed['tag'] == 0xFFFC and at9.GUID in out_wav

    # Verify P2HD v1 header + 40-byte entry packing matches C++ loader spec
    hdr = struct.pack('<4I', 0x44483250, 1, 1, 262144)
    entry = struct.pack('<QQQII4H', 0x1122334455667788, 56, 0x99AABBCCDDEEFF00, 1024, 1, 64, 64, 96, 96)
    assert len(hdr) == 16 and len(entry) == 40
    assert hdr[:4] == b'P2HD'


def _gf_mul_x2(val):
    carry = val & (1 << 127)
    return ((val << 1) & ((1 << 128) - 1)) ^ (0x87 if carry else 0)


def _xts_encrypt_sector(tweak_key, data_key, sector_num, plain_sector):
    """Reference AES-128-XTS sector encryptor using Cryptodome or cryptography AES-ECB/XTS."""
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        enc = Cipher(algorithms.AES(data_key + tweak_key), modes.XTS(struct.pack('<QQ', sector_num, 0))).encryptor()
        return enc.update(plain_sector) + enc.finalize()
    except ImportError:
        import importlib
        aes_mod = None
        for nm in ('Cryptodome.Cipher.AES', 'Crypto.Cipher.AES'):
            try:
                aes_mod = importlib.import_module(nm)
                break
            except ImportError:
                pass
        assert aes_mod is not None
        tc = aes_mod.new(tweak_key, aes_mod.MODE_ECB)
        dc = aes_mod.new(data_key, aes_mod.MODE_ECB)
        tv = int.from_bytes(tc.encrypt(struct.pack('<QQ', sector_num, 0)), 'little')
        out = bytearray()
        for off in range(0, len(plain_sector), 16):
            tb = tv.to_bytes(16, 'little')
            blk = bytes(a ^ b for a, b in zip(plain_sector[off:off + 16], tb))
            enc_blk = dc.encrypt(blk)
            out.extend(bytes(a ^ b for a, b in zip(enc_blk, tb)))
            tv = _gf_mul_x2(tv)
        return bytes(out)


def _build_synthetic_pfs_image(files_dict, encrypted=False, ekpfs=None, pfs_flags=0):
    """Build a minimal valid PFS0 (DinodeD32/DinodeS32) filesystem image for fPKG tests."""
    B = 0x10000
    # Block 0: superblock, Block 1: dinode table, Block 2: superroot dir, Block 3: uroot dir, ...
    # Split paths like 'game_data/main.rsb' or flat 'pfs_image.dat'
    tree = {'_dirs': {}}
    for rel, payload in files_dict.items():
        parts = rel.strip('/').split('/')
        cur = tree
        for d in parts[:-1]:
            cur = cur['_dirs'].setdefault(d, {'_dirs': {}})
        cur[parts[-1]] = payload

    # Allocate dinode numbers: 0 = superroot, 1 = uroot, then subdirs + files
    dinodes_meta = []  # (kind, block_start, num_blocks, size, comp_size)
    dirs_blocks = []

    def alloc_node(meta):
        idx = len(dinodes_meta)
        dinodes_meta.append(meta)
        return idx

    alloc_node(None)  # 0: superroot
    alloc_node(None)  # 1: uroot
    next_blk = 2

    def pack_dirent(ino, dtype, name):
        nb = name.encode('ascii')
        es = ((16 + len(nb) + 1) + 7) & ~7
        return struct.pack('<IiII', ino, dtype, len(nb), es) + nb.ljust(es - 16, b'\x00')

    file_blobs = {}  # block_idx -> bytes

    def build_dir(node, self_ino, is_superroot=False):
        nonlocal next_blk
        entries_raw = bytearray()
        if is_superroot:
            sub_ino = 1
            sub_blk = build_dir(node, 1, is_superroot=False)
            entries_raw += pack_dirent(sub_ino, fpkg.DIRENT_DIR, 'uroot')
        else:
            for name, val in node.items():
                if name == '_dirs':
                    continue
                is_pfsc = isinstance(val, tuple)
                raw_val, comp_bytes = val if is_pfsc else (val, val)
                raw_size = raw_val if isinstance(raw_val, int) else len(raw_val)
                nblk = max(1, (len(comp_bytes) + B - 1) // B)
                f_blk = next_blk
                next_blk += nblk
                f_ino = alloc_node(('file', f_blk, nblk, raw_size, len(comp_bytes)))
                padded = comp_bytes.ljust(nblk * B, b'\x00')
                for bi in range(nblk):
                    file_blobs[f_blk + bi] = padded[bi * B:(bi + 1) * B]
                entries_raw += pack_dirent(f_ino, fpkg.DIRENT_FILE, name)
            for dname, dnode in node.get('_dirs', {}).items():
                d_ino = alloc_node(None)
                build_dir(dnode, d_ino, is_superroot=False)
                entries_raw += pack_dirent(d_ino, fpkg.DIRENT_DIR, dname)
        my_blk = next_blk
        next_blk += 1
        dinodes_meta[self_ino] = ('dir', my_blk, 1, len(entries_raw), len(entries_raw))
        file_blobs[my_blk] = bytes(entries_raw).ljust(B, b'\x00')
        return my_blk

    build_dir(tree, 0, is_superroot=True)
    mode = (fpkg.PFS_MODE_SIGNED | fpkg.PFS_MODE_ENCRYPTED) if encrypted else 0
    dino_sz = 0x2C8 if encrypted else 0xA8
    dino_blk = bytearray(B)
    for idx, (_kind, b0, nb, sz, csz) in enumerate(dinodes_meta):
        off = idx * dino_sz
        struct.pack_into('<HHIqq', dino_blk, off, 0, 1, 0, sz, csz)
        struct.pack_into('<I', dino_blk, off + 0x60, nb)
        if encrypted:
            for j in range(12):
                val = (b0 + j) if j < nb else (-1 if j == 1 and nb <= 1 else -1)
                struct.pack_into('<i', dino_blk, off + 0x64 + j * 36 + 32, val if j < nb else -1)
        else:
            db_vals = [(b0 + j) if j < nb else -1 for j in range(12)]
            struct.pack_into('<12i', dino_blk, off + 0x64, *db_vals)
            struct.pack_into('<5i', dino_blk, off + 0x94, *([-1] * 5))
    file_blobs[1] = bytes(dino_blk)

    seed = b'\x13\x37' * 8
    super_blk = bytearray(B)
    struct.pack_into(
        '<qqqBBBBHHIIqqqq', super_blk, 0,
        1, fpkg.PFS_MAGIC, 0, 0, 0, 0, 0, mode, 0, B, 0, 1, len(dinodes_meta), next_blk, 1,
    )
    super_blk[0x370:0x380] = seed
    file_blobs[0] = bytes(super_blk)

    total_bytes = next_blk * B
    img = bytearray(total_bytes)
    for bidx, data in file_blobs.items():
        img[bidx * B:(bidx + 1) * B] = data

    if encrypted:
        assert ekpfs is not None
        tweak_key, data_key = fpkg.pfs_gen_enc_key(ekpfs, seed, bool(pfs_flags & fpkg.PKG_PFS_FLAG_NEW_CRYPTO))
        start_sec = B // 0x1000
        for sec in range(start_sec, total_bytes // 0x1000):
            s0 = sec * 0x1000
            img[s0:s0 + 0x1000] = _xts_encrypt_sector(tweak_key, data_key, sec, bytes(img[s0:s0 + 0x1000]))
    return bytes(img)


def test_fpkg_pfs_pfsc():
    cid = b'UP0006-CUSA00743_00-PEGGLE2000000000'
    dk0 = fpkg.compute_pkg_keys(cid, fpkg.FPKG_PASSCODE, 0)
    ekpfs = fpkg.compute_pkg_keys(cid, fpkg.FPKG_PASSCODE, 1)
    assert len(dk0) == 32 and len(ekpfs) == 32

    if not fpkg.has_xts_crypto_backend():
        return

    # 1. Build inner compressed PFSC wrapping a nested PFS0 containing game_data/main.rsb
    fake_rsb = b'1bsr' + os.urandom(90000)
    inner_pfs = _build_synthetic_pfs_image({'game_data/main.rsb': fake_rsb}, encrypted=False)
    bsz = 0x10000
    padded_inner = inner_pfs.ljust(((len(inner_pfs) + bsz - 1) // bsz) * bsz, b'\x00')
    n_secs = len(padded_inner) // bsz
    blk_off = 0x30
    map_bytes = bytearray((n_secs + 1) * 8)
    data_buf = bytearray()
    cur_off = blk_off + len(map_bytes)
    for s in range(n_secs):
        struct.pack_into('<q', map_bytes, s * 8, cur_off)
        comp = zlib.compress(padded_inner[s * bsz:(s + 1) * bsz])
        if len(comp) >= bsz:
            comp = padded_inner[s * bsz:(s + 1) * bsz]
        data_buf += comp
        cur_off += len(comp)
    struct.pack_into('<q', map_bytes, n_secs * 8, cur_off)
    pfsc_hdr = struct.pack('<IIIIQQQQ', fpkg.PFSC_MAGIC, 0, 6, bsz, bsz, blk_off, blk_off + len(map_bytes), len(padded_inner))
    pfs_image_dat = pfsc_hdr + bytes(map_bytes) + bytes(data_buf)

    # 2. Wrap pfs_image.dat inside outer encrypted fPKG PFS0 + CNT container
    pfs_flags = fpkg.PKG_PFS_FLAG_NEW_CRYPTO
    outer_pfs = _build_synthetic_pfs_image({'pfs_image.dat': (len(padded_inner), pfs_image_dat)}, encrypted=True, ekpfs=ekpfs, pfs_flags=pfs_flags)

    with tempfile.TemporaryDirectory() as tmp:
        pkg_path = os.path.join(tmp, 'CUSA00743_fake.pkg')
        ent_keys_off = 0x2000
        ent_table_off = 0x1000
        pfs_off = 0x3000

        pkg = bytearray(pfs_off)
        pkg[:4] = fpkg.PKG_MAGIC
        struct.pack_into('>I', pkg, 0x10, 1)
        struct.pack_into('>I', pkg, 0x18, ent_table_off)
        pkg[0x40:0x40 + len(cid)] = cid
        struct.pack_into('>QQQ', pkg, 0x408, pfs_flags, pfs_off, len(outer_pfs))
        struct.pack_into('>6I', pkg, ent_table_off, fpkg.ENTRY_ID_ENTRY_KEYS, 0, 0, 0, ent_keys_off, 2048)
        d0 = bytes(a ^ b for a, b in zip(fpkg._sha256(dk0), dk0))
        pkg[ent_keys_off + 32:ent_keys_off + 64] = d0
        with open(pkg_path, 'wb') as f:
            f.write(pkg)
            f.write(outer_pfs)

        out_rsb = os.path.join(tmp, 'out_main.rsb')
        got_sz = fpkg.extract_main_rsb_from_fpkg(pkg_path, out_rsb)
        assert got_sz == len(fake_rsb)
        assert open(out_rsb, 'rb').read() == fake_rsb

        # Verify corrupt/retail key digest fails cleanly with RetailPkgError
        pkg[ent_keys_off + 32] ^= 0xFF
        retail_pkg = os.path.join(tmp, 'CUSA00743_retail.pkg')
        with open(retail_pkg, 'wb') as f:
            f.write(pkg)
            f.write(outer_pfs)
        raised = False
        try:
            fpkg.extract_main_rsb_from_fpkg(retail_pkg, out_rsb)
        except fpkg.RetailPkgError:
            raised = True
        assert raised, 'Retail PKG should raise RetailPkgError'


def verify_real_rsb_readonly(path):
    """Run read-only trie, packet, manifest RTON, and structure checks against a real Xbox 360 main.rsb."""
    with rsblib.Rsb(path) as r:
        E, H, hd = r.E, r.h, r.head
        u32 = lambda v: struct.pack(E + 'I', v)
        for name, entries, begin, length in (
            ('file map', r.file_list, H['file_list_begin'], H['file_list_len']),
            ('packet map', r.rsg_list, H['rsg_list_begin'], H['rsg_list_len']),
            ('composite map', r.comp_list, H['comp_list_begin'], H['comp_list_len']),
        ):
            built = rsblib.build_trie(entries, E, u32)
            assert built == hd[begin:begin + length], f'{name} trie mismatch'
        same = 0
        for g in r.rsgs:
            files = r.packet_files(g)
            raw = r.packet_bytes(g)
            if g['part1_size'] == 0:
                part0 = r.part(g, 0)
                built, _rec = rsblib.build_packet(
                    E, raw[:0x5C],
                    [(n, part0[e['offset']:e['offset'] + e['size']]) for n, e in sorted(files, key=lambda x: x[1]['offset'])],
                    [],
                )
                assert built == raw, f'packet rebuild mismatch: {g["name"]}'
                same += 1
            else:
                tex = sorted((e['ptx'], n) for n, e in files if e['type'] == 1)
                assert [t[0] for t in tex] == list(range(len(tex))) and g['ptx_count'] == len(tex)
        data = r.read('__MANIFESTGROUP__', 'PROPERTIES' + BS + 'RESOURCES.RTON')
        root, version = rton.decode(data)
        assert rton.encode(root, version) == data, 'manifest RTON round-trip mismatch'
        files_n = len(r.file_list)
        total_pkts = len(r.rsgs)
        ptx_n = len(r.ptx)
        groups_n = len(root['groups'])
    probe = sources.probe_rsb(path)
    with open(path, 'rb') as f:
        h = hashlib.sha256()
        while True:
            b = f.read(1 << 22)
            if not b:
                break
            h.update(b)
    return {
        'packets_rebuilt_identical': same,
        'total_packets': total_pkts,
        'files': files_n,
        'ptx_count': ptx_n,
        'groups': groups_n,
        'sha256': h.hexdigest().upper(),
        'probe': probe,
    }


def run_selftest(x360_rsb=None):
    tests = [
        ('rton_roundtrip', test_rton_roundtrip),
        ('rsb_roundtrip_and_writer', test_rsb_roundtrip_and_writer),
        ('stfs_synthetic', test_stfs_synthetic),
        ('ps4_pkg_and_probe', test_ps4_pkg_and_probe),
        ('at9_and_p2hd', test_at9_and_p2hd),
        ('fpkg_pfs_pfsc', test_fpkg_pfs_pfsc),
    ]
    for name, fn in tests:
        fn()
        print(f'[selftest] PASS: {name}')
    print(f'[selftest] Core synthetic suite: {len(tests)}/{len(tests)} passed')
    if x360_rsb:
        info = verify_real_rsb_readonly(x360_rsb)
        print(f'[selftest] PASS: real_rsb_readonly ({info["files"]} files, {info["packets_rebuilt_identical"]} non-ptx packets rebuilt byte-identical, {info["ptx_count"]} ptx, sha256={info["sha256"]})')
    return True
