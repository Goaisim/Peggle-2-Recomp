# SPDX-License-Identifier: GPL-3.0-or-later
# Clean-room PS4 fPKG / PFS0 / PFSC extractor implemented from public Orbis package format specifications.
# Uses ONLY the public all-zero fPKG passcode ("00000000000000000000000000000000") and zero Sony retail keys.
"""Direct PlayStation 4 fPKG (PFS0 / PFSC) reader and game_data/main.rsb extractor."""

import hashlib
import hmac
import importlib
import os
import struct
import zlib

PKG_MAGIC = b'\x7fCNT'
PFS_MAGIC = 20130315
PFSC_MAGIC = 0x43534650  # 'PFSC'
ENTRY_ID_ENTRY_KEYS = 0x00000010
FPKG_PASSCODE = '00000000000000000000000000000000'

PFS_MODE_SIGNED = 0x1
PFS_MODE_64BIT = 0x2
PFS_MODE_ENCRYPTED = 0x4
PKG_PFS_FLAG_NEW_CRYPTO = 0x2000000000000000

DIRENT_FILE = 2
DIRENT_DIR = 3

_XTS_SECTOR_SIZE = 0x1000


class RetailPkgError(RuntimeError):
    """Raised when a PS4 .pkg is retail-encrypted rather than fake-signed (0000...0000)."""


def has_xts_crypto_backend():
    """Return True if a fast AES backend (`cryptography` or `Cryptodome`/`Crypto`) is available."""
    for mod in ('cryptography.hazmat.primitives.ciphers', 'Cryptodome.Cipher.AES', 'Crypto.Cipher.AES'):
        try:
            importlib.import_module(mod)
            return True
        except Exception:
            continue
    return False


def _sha256(data):
    return hashlib.sha256(data).digest()


def _hmac_sha256(key, data):
    return hmac.new(key, data, hashlib.sha256).digest()


def compute_pkg_keys(content_id, passcode, index):
    """Derive PS4 PKG key `dk[index]` from 36-char ContentID and 32-char passcode."""
    if isinstance(content_id, bytes):
        cid_bytes = content_id[:36]
    else:
        cid_bytes = content_id.encode('ascii', errors='strict')
    if len(cid_bytes) != 36:
        raise ValueError(f'PS4 ContentID must be 36 ASCII bytes, got {len(cid_bytes)}')
    if isinstance(passcode, str):
        pass_bytes = passcode.encode('ascii', errors='strict')
    else:
        pass_bytes = passcode
    if len(pass_bytes) != 32:
        raise ValueError(f'PS4 fPKG passcode must be 32 bytes, got {len(pass_bytes)}')

    cid_padded = cid_bytes.ljust(48, b'\x00')
    buf = _sha256(struct.pack('>I', index)) + _sha256(cid_padded) + pass_bytes
    return _sha256(buf)


def pfs_gen_enc_key(ekpfs, seed, new_crypt=False):
    """Derive (tweak_key, data_key) 16-byte AES-128-XTS pair from ekpfs and 16-byte PFS seed."""
    hmac_key = _hmac_sha256(ekpfs, seed) if new_crypt else ekpfs
    enc_key = _hmac_sha256(hmac_key, struct.pack('<I', 1) + seed)
    return enc_key[:16], enc_key[16:32]


def _xor_bytes(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def _make_xts_decryptor(tweak_key, data_key):
    """Return a fast callable `decrypt_sector(sector_num, sector_bytes) -> bytes`."""
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        full_key = data_key + tweak_key

        def _dec_cryptography(sector_num, sector_bytes):
            tweak = struct.pack('<QQ', sector_num, 0)
            cipher = Cipher(algorithms.AES(full_key), modes.XTS(tweak))
            dec = cipher.decryptor()
            return dec.update(sector_bytes) + dec.finalize()

        return _dec_cryptography
    except ImportError:
        pass

    aes_mod = None
    for name in ('Cryptodome.Cipher.AES', 'Crypto.Cipher.AES'):
        try:
            aes_mod = importlib.import_module(name)
            break
        except ImportError:
            continue
    if aes_mod is None:
        raise RuntimeError(
            'Extracting encrypted PS4 fPKG files requires the Python `cryptography` package '
            '(run `python -m pip install cryptography` or use the GUI "Install Missing Packages" button).'
        )

    tweak_cipher = aes_mod.new(tweak_key, aes_mod.MODE_ECB)
    data_cipher = aes_mod.new(data_key, aes_mod.MODE_ECB)
    poly_hi_mask = 1 << 127
    full_128_mask = (1 << 128) - 1

    try:
        import numpy as np  # Optional vectorized XOR speedup when pycryptodome is used without cryptography
    except ImportError:
        np = None

    def _dec_ecb(sector_num, sector_bytes):
        nblocks = len(sector_bytes) // 16
        tweak_val = int.from_bytes(tweak_cipher.encrypt(struct.pack('<QQ', sector_num, 0)), 'little')
        tweaks = bytearray(len(sector_bytes))
        for i in range(0, len(sector_bytes), 16):
            tweaks[i:i + 16] = tweak_val.to_bytes(16, 'little')
            carry = tweak_val & poly_hi_mask
            tweak_val = ((tweak_val << 1) & full_128_mask) ^ (0x87 if carry else 0)
        if np is not None:
            s_arr = np.frombuffer(sector_bytes, dtype=np.uint64).reshape(nblocks, 2)
            t_arr = np.frombuffer(tweaks, dtype=np.uint64).reshape(nblocks, 2)
            plain = data_cipher.decrypt(np.bitwise_xor(s_arr, t_arr).tobytes())
            p_arr = np.frombuffer(plain, dtype=np.uint64).reshape(nblocks, 2)
            return np.bitwise_xor(p_arr, t_arr).tobytes()
        xored = bytes(a ^ b for a, b in zip(sector_bytes, tweaks))
        plain = data_cipher.decrypt(xored)
        return bytes(a ^ b for a, b in zip(plain, tweaks))

    return _dec_ecb


class _FileSliceReader:
    """Bounded random-access reader over a slice [base, base + size) of an open binary file."""

    def __init__(self, fp, base, size):
        self._fp = fp
        self._base = base
        self.size = size

    def read(self, offset, length):
        if offset < 0 or offset >= self.size:
            return b''
        n = min(length, self.size - offset)
        self._fp.seek(self._base + offset)
        data = self._fp.read(n)
        if len(data) < n:
            raise EOFError(f'Unexpected EOF reading slice at 0x{self._base + offset:x}')
        return data


class _XtsDecryptReader:
    """Sector-aligned AES-128-XTS stream wrapper over an underlying random-access reader."""

    def __init__(self, backing, tweak_key, data_key, start_sector, sector_size=_XTS_SECTOR_SIZE):
        self._backing = backing
        self._decrypt_sector = _make_xts_decryptor(tweak_key, data_key)
        self._start_sector = start_sector
        self._sector_size = sector_size
        self.size = backing.size

    def read(self, offset, length):
        if length <= 0:
            return b''
        first_sector = offset // self._sector_size
        last_sector = (offset + length - 1) // self._sector_size
        out = bytearray()
        for sec in range(first_sector, last_sector + 1):
            raw = self._backing.read(sec * self._sector_size, self._sector_size)
            if len(raw) < self._sector_size:
                raw = raw.ljust(self._sector_size, b'\x00')
            dec = self._decrypt_sector(sec, raw) if sec >= self._start_sector else raw
            out.extend(dec)
        rel = offset - first_sector * self._sector_size
        return bytes(out[rel:rel + length])


class _ChunkedReader:
    """Random-access reader across non-contiguous PFS blocks."""

    def __init__(self, backing, block_size, blocks, total_size):
        self._backing = backing
        self._block_size = block_size
        self._blocks = blocks
        self.size = total_size

    def read(self, offset, length):
        if length <= 0 or offset >= self.size:
            return b''
        remain = min(length, self.size - offset)
        pos = offset
        out = bytearray()
        while remain > 0:
            bidx = pos // self._block_size
            boff = pos % self._block_size
            take = min(remain, self._block_size - boff)
            if bidx >= len(self._blocks) or self._blocks[bidx] < 0:
                raise ValueError(f'Corrupt PFS block map index {bidx}')
            phys = self._blocks[bidx] * self._block_size + boff
            out.extend(self._backing.read(phys, take))
            pos += take
            remain -= take
        return bytes(out)


class PfscReader:
    """Random-access reader over a compressed PFSC layer inside pfs_image.dat."""

    def __init__(self, backing):
        self._backing = backing
        hdr = backing.read(0, 0x30)
        if len(hdr) < 0x30:
            raise ValueError('Truncated PFSC header')
        magic, unk4, _unk8, block_sz, block_sz2, block_offsets, _data_start, data_len = struct.unpack(
            '<IIIIQQQQ', hdr
        )
        if magic != PFSC_MAGIC:
            raise ValueError(f'Missing PFSC magic (got 0x{magic:08x})')
        if unk4 != 0 or block_sz == 0 or block_sz != block_sz2:
            raise ValueError('Invalid PFSC header parameters')
        self.block_size = block_sz
        self.size = data_len
        num_blocks = data_len // block_sz2
        map_bytes = backing.read(block_offsets, (num_blocks + 1) * 8)
        self._sector_map = struct.unpack(f'<{num_blocks + 1}q', map_bytes)

    def read_sector(self, idx):
        start = self._sector_map[idx]
        comp_len = self._sector_map[idx + 1] - start
        if comp_len == self.block_size:
            return self._backing.read(start, self.block_size)
        if comp_len > self.block_size or comp_len <= 2:
            return bytes(self.block_size)
        compressed = self._backing.read(start, comp_len)
        try:
            data = zlib.decompress(compressed)
        except zlib.error:
            data = zlib.decompress(compressed[2:], -zlib.MAX_WBITS)
        if len(data) < self.block_size:
            data = data + bytes(self.block_size - len(data))
        return data[:self.block_size]

    def read(self, offset, length):
        if length <= 0 or offset >= self.size:
            return b''
        remain = min(length, self.size - offset)
        pos = offset
        out = bytearray()
        while remain > 0:
            sec = pos // self.block_size
            sec_off = pos % self.block_size
            take = min(remain, self.block_size - sec_off)
            sec_data = self.read_sector(sec)
            out.extend(sec_data[sec_off:sec_off + take])
            pos += take
            remain -= take
        return bytes(out)


class PfsImage:
    """Minimal read-only PFS filesystem parser supporting DinodeD32, DinodeS32, DinodeS64 & XTS."""

    def __init__(self, reader, pfs_flags=0, ekpfs=None):
        self._reader = reader
        hdr_bytes = reader.read(0, 0x400)
        if len(hdr_bytes) < 0x380:
            raise ValueError('Truncated PFS superblock header')

        version, magic, _id, _f, _c, _ro, _rsv, mode, _u1, blocksz, _nb, _nblk, dinode_cnt, _ndb, dinode_blocks = struct.unpack_from(
            '<qqqBBBBHHIIqqqq', hdr_bytes, 0
        )
        if version != 1 or magic != PFS_MAGIC:
            raise ValueError(f'Invalid PFS superblock (version={version}, magic={magic})')
        if blocksz < _XTS_SECTOR_SIZE or (blocksz & (blocksz - 1)) != 0:
            raise ValueError(f'Unsupported PFS block size: 0x{blocksz:x}')

        self.mode = mode
        self.block_size = blocksz
        self.seed = hdr_bytes[0x370:0x380]

        if mode & PFS_MODE_ENCRYPTED:
            if ekpfs is None:
                raise RetailPkgError('PFS image is encrypted and passcode could not unlock EKPFS')
            tweak_key, data_key = pfs_gen_enc_key(
                ekpfs, self.seed, new_crypt=bool(pfs_flags & PKG_PFS_FLAG_NEW_CRYPTO)
            )
            self._reader = _XtsDecryptReader(
                self._reader, tweak_key, data_key, start_sector=blocksz // _XTS_SECTOR_SIZE
            )

        is_64 = bool(mode & PFS_MODE_64BIT)
        is_signed = bool(mode & PFS_MODE_SIGNED)
        if is_signed and is_64:
            dino_fmt = 's64'
            dino_size = 0x310
        elif is_signed:
            dino_fmt = 's32'
            dino_size = 0x2C8
        else:
            dino_fmt = 'd32'
            dino_size = 0xA8

        max_per_sector = blocksz // dino_size
        self._dinodes = []
        for blk in range(dinode_blocks):
            sec = self._reader.read(blocksz + blk * blocksz, blocksz)
            for j in range(max_per_sector):
                if len(self._dinodes) >= dinode_cnt:
                    break
                self._dinodes.append(self._parse_dinode(sec, j * dino_size, dino_fmt))
            if len(self._dinodes) >= dinode_cnt:
                break

        self._tree = self._load_dir(0)
        uroot = self._tree['children'].get('uroot')
        if not uroot or uroot['kind'] != 'dir':
            raise ValueError('Invalid PFS image: missing /uroot directory')
        self.uroot = uroot

    @staticmethod
    def _parse_dinode(buf, off, fmt):
        _mode, _nlink, flags, size, size_comp = struct.unpack_from('<HHIqq', buf, off)
        if fmt == 's64':
            blocks = struct.unpack_from('<Q', buf, off + 0x60)[0]
            db_off = off + 0x68
            db = [struct.unpack_from('<q', buf, db_off + i * 40 + 32)[0] for i in range(12)]
            ib_off = db_off + 12 * 40
            ib = [struct.unpack_from('<q', buf, ib_off + i * 40 + 32)[0] for i in range(5)]
            blk_count = blocks & 0xFFFFFFFF
        elif fmt == 's32':
            blk_count = struct.unpack_from('<I', buf, off + 0x60)[0]
            db_off = off + 0x64
            db = [struct.unpack_from('<i', buf, db_off + i * 36 + 32)[0] for i in range(12)]
            ib_off = db_off + 12 * 36
            ib = [struct.unpack_from('<i', buf, ib_off + i * 36 + 32)[0] for i in range(5)]
        else:
            blk_count = struct.unpack_from('<I', buf, off + 0x60)[0]
            db = list(struct.unpack_from('<12i', buf, off + 0x64))
            ib = list(struct.unpack_from('<5i', buf, off + 0x94))
        return {
            'flags': flags,
            'size': size,
            'size_compressed': size_comp,
            'blocks': blk_count,
            'db': db,
            'ib': ib,
        }

    def _file_blocks(self, ino):
        count = ino['blocks']
        if count <= 1 or ino['db'][1] == -1:
            return None
        blocks = [0] * count
        take_direct = min(12, count)
        for i in range(take_direct):
            blocks[i] = ino['db'][i]
        idx = 12
        is_64 = bool(self.mode & PFS_MODE_64BIT)
        entry_sz = 40 if is_64 else 36
        ptr_fmt = '<q' if is_64 else '<i'
        sigs_per_blk = self.block_size // entry_sz

        if idx < count and ino['ib'][0] >= 0:
            blk_data = self._reader.read(ino['ib'][0] * self.block_size, self.block_size)
            take = min(count - idx, sigs_per_blk)
            for i in range(take):
                blocks[idx + i] = struct.unpack_from(ptr_fmt, blk_data, i * entry_sz + 32)[0]
            idx += take

        if idx < count and ino['ib'][1] >= 0:
            lvl1 = self._reader.read(ino['ib'][1] * self.block_size, self.block_size)
            j = 0
            while idx < count and j < sigs_per_blk:
                sub_blk = struct.unpack_from(ptr_fmt, lvl1, j * entry_sz + 32)[0]
                lvl0 = self._reader.read(sub_blk * self.block_size, self.block_size)
                take = min(count - idx, sigs_per_blk)
                for i in range(take):
                    blocks[idx + i] = struct.unpack_from(ptr_fmt, lvl0, i * entry_sz + 32)[0]
                idx += take
                j += 1

        if all(blocks[i - 1] + 1 == blocks[i] for i in range(1, len(blocks))):
            return None
        return blocks

    def _load_dir(self, dinode_idx):
        ino = self._dinodes[dinode_idx]
        if ino['blocks'] < 1 or ino['db'][0] < 1:
            raise ValueError(f'Corrupt PFS directory inode {dinode_idx}')
        children = {}
        blk_list = self._file_blocks(ino) or list(range(ino['db'][0], ino['db'][0] + ino['blocks']))
        for blk in blk_list:
            buf = self._reader.read(blk * self.block_size, self.block_size)
            pos = 0
            while pos + 16 <= self.block_size:
                ino_num, dtype, namelen, entsize = struct.unpack_from('<IiII', buf, pos)
                if entsize == 0:
                    break
                name = buf[pos + 16:pos + 16 + namelen].split(b'\x00', 1)[0].decode('utf-8', errors='replace')
                if dtype == DIRENT_FILE:
                    fino = self._dinodes[ino_num]
                    children[name] = {
                        'kind': 'file',
                        'ino': ino_num,
                        'offset': fino['db'][0] * self.block_size,
                        'size': fino['size'],
                        'size_compressed': fino['size_compressed'],
                        'blocks': self._file_blocks(fino),
                    }
                elif dtype == DIRENT_DIR:
                    children[name] = {
                        'kind': 'dir',
                        'ino': ino_num,
                        'children': self._load_dir(ino_num)['children'],
                    }
                pos += entsize
        return {'kind': 'dir', 'ino': dinode_idx, 'children': children}

    def find_file_case_insensitive(self, rel_path):
        """Find file under uroot by '/'-separated path (case-insensitive)."""
        parts = [p.lower() for p in rel_path.strip('/').split('/') if p]
        node = self.uroot
        for part in parts:
            children = node.get('children', {})
            nxt = next((v for k, v in children.items() if k.lower() == part), None)
            if nxt is None:
                return None
            node = nxt
        return node if node.get('kind') == 'file' else None

    def open_file_reader(self, file_node, decompress=True):
        """Return a random-access reader for `file_node`, unwrapping PFSC if compressed."""
        blocks = file_node['blocks']
        if blocks is not None:
            raw_len = len(blocks) * self.block_size
            view = _ChunkedReader(self._reader, self.block_size, blocks, raw_len)
        else:
            sz = file_node['size_compressed'] if (decompress and file_node['size'] != file_node['size_compressed']) else file_node['size']
            view = _FileSliceReader(self._reader._fp, self._reader._base + file_node['offset'], sz) if isinstance(self._reader, _FileSliceReader) else _OffsetReader(self._reader, file_node['offset'], sz)
        if decompress and file_node['size'] != file_node['size_compressed']:
            return PfscReader(view)
        return view


class _OffsetReader:
    def __init__(self, backing, base, size):
        self._backing = backing
        self._base = base
        self.size = size

    def read(self, offset, length):
        if offset < 0 or offset >= self.size:
            return b''
        return self._backing.read(self._base + offset, min(length, self.size - offset))


def parse_pkg_header(fp):
    """Parse PS4 PKG header + meta entries; return dict with ContentID, fPKG status, and PFS offsets."""
    fp.seek(0)
    head = fp.read(0x4A0)
    if len(head) < 0x420 or head[:4] != PKG_MAGIC:
        raise ValueError('Not a valid PS4 PKG container (missing \\x7fCNT magic)')

    entry_count = struct.unpack_from('>I', head, 0x10)[0]
    entry_table_offset = struct.unpack_from('>I', head, 0x18)[0]
    cid_raw = head[0x40:0x64].split(b'\x00', 1)[0]
    content_id = cid_raw.decode('ascii', errors='replace')
    pfs_flags = struct.unpack_from('>Q', head, 0x408)[0]
    pfs_offset = struct.unpack_from('>Q', head, 0x410)[0]
    pfs_size = struct.unpack_from('>Q', head, 0x418)[0]

    metas = []
    if entry_count <= 4096 and entry_table_offset >= 0x400:
        fp.seek(entry_table_offset)
        raw_table = fp.read(entry_count * 0x20)
        for i in range(0, len(raw_table) - 0x1F, 0x20):
            eid, _noff, _f1, _f2, data_off, data_sz = struct.unpack_from('>6I', raw_table, i)
            metas.append((eid, data_off, data_sz))

    ekpfs = None
    is_fpkg = False
    if len(cid_raw) == 36:
        keys_meta = next((m for m in metas if m[0] == ENTRY_ID_ENTRY_KEYS and m[2] >= 0x100), None)
        if keys_meta is not None:
            fp.seek(keys_meta[1])
            keys_blob = fp.read(keys_meta[2])
            if len(keys_blob) >= 64:
                dk0 = compute_pkg_keys(cid_raw, FPKG_PASSCODE, 0)
                if _xor_bytes(_sha256(dk0), dk0) == keys_blob[32:64]:
                    is_fpkg = True
                    ekpfs = compute_pkg_keys(cid_raw, FPKG_PASSCODE, 1)

    return {
        'content_id': content_id,
        'title_id': content_id[7:16] if len(content_id) >= 16 else '',
        'pfs_flags': pfs_flags,
        'pfs_offset': pfs_offset,
        'pfs_size': pfs_size,
        'is_fpkg': is_fpkg,
        'ekpfs': ekpfs,
    }


def extract_main_rsb_from_fpkg(pkg_path, dest_rsb_path, progress_cb=None):
    """Stream `game_data/main.rsb` (or `main.rsb`) out of a PS4 fPKG directly to `dest_rsb_path`.
    Raises RetailPkgError if the .pkg is retail-encrypted (non-zero passcode)."""
    with open(pkg_path, 'rb') as fp:
        info = parse_pkg_header(fp)
        if info['pfs_size'] == 0:
            raise ValueError(f'PS4 PKG contains no PFS image payload: {pkg_path}')
        if not info['is_fpkg'] or info['ekpfs'] is None:
            raise RetailPkgError(
                f'Retail-encrypted PS4 .pkg detected (content_id={info["content_id"] or "unknown"}). '
                'Only PS4 fake PKGs (fPKG, public all-zero 00000000000000000000000000000000 passcode) '
                'or pre-extracted CUSA00743 folders are supported because retail Sony keys are never shipped.'
            )

        outer_slice = _FileSliceReader(fp, info['pfs_offset'], info['pfs_size'])
        outer_pfs = PfsImage(outer_slice, pfs_flags=info['pfs_flags'], ekpfs=info['ekpfs'])

        # Support direct game_data/main.rsb or nested pfs_image.dat (compressed PFSC) inside outer PFS.
        target_reader = None
        target_size = 0
        for cand in ('game_data/main.rsb', 'main.rsb', 'Image0/game_data/main.rsb'):
            fn = outer_pfs.find_file_case_insensitive(cand)
            if fn is not None:
                target_size = fn['size']
                target_reader = outer_pfs.open_file_reader(fn, decompress=True)
                break

        if target_reader is None:
            inner_file = outer_pfs.find_file_case_insensitive('pfs_image.dat')
            if inner_file is None:
                raise FileNotFoundError(
                    f'No game_data/main.rsb or pfs_image.dat found inside fPKG: {pkg_path}'
                )
            inner_view = outer_pfs.open_file_reader(inner_file, decompress=True)
            inner_pfs = PfsImage(inner_view)
            for cand in ('game_data/main.rsb', 'main.rsb'):
                fn = inner_pfs.find_file_case_insensitive(cand)
                if fn is not None:
                    target_size = fn['size']
                    target_reader = inner_pfs.open_file_reader(fn, decompress=True)
                    break

        if target_reader is None:
            raise FileNotFoundError(f'No game_data/main.rsb found inside PS4 fPKG: {pkg_path}')

        os.makedirs(os.path.dirname(os.path.abspath(dest_rsb_path)), exist_ok=True)
        tmp_path = dest_rsb_path + '.tmp'
        chunk = 1 << 22  # 4 MiB streaming copy
        pos = 0
        with open(tmp_path, 'wb') as out:
            while pos < target_size:
                to_read = min(chunk, target_size - pos)
                data = target_reader.read(pos, to_read)
                if not data:
                    raise EOFError(f'Short read extracting main.rsb from fPKG at {pos}/{target_size}')
                out.write(data)
                pos += len(data)
                if progress_cb is not None:
                    progress_cb(pos, target_size)
        os.replace(tmp_path, dest_rsb_path)
    return target_size


if __name__ == '__main__':
    import argparse
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('pkg', help='Path to PS4 CUSA00743 .pkg (fPKG)')
    ap.add_argument('--out', default='', help='Optional output main.rsb path')
    args = ap.parse_args()
    with open(args.pkg, 'rb') as f:
        meta = parse_pkg_header(f)
    print(
        f'ContentID={meta["content_id"]} fPKG={meta["is_fpkg"]} '
        f'pfs_offset=0x{meta["pfs_offset"]:x} pfs_size={meta["pfs_size"]}'
    )
    if args.out:
        sz = extract_main_rsb_from_fpkg(args.pkg, args.out)
        print(f'Extracted {sz:,} bytes -> {args.out}')
