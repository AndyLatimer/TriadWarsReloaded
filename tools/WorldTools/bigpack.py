"""Write a UFG .big/.bix archive pair (Triad Wars 1.6.0.0 index layout).

Entries are copied from other archives byte for byte (still compressed), so
nothing is re-encoded. Index layout (offsets from the start of the .bix):

  0x00  qChunk header: 0x2C5C40A8, size, size, 0
  0x28  resource UID = qSymbol CRC of the archive name (case sensitive)
  0x40  type UID 0x2AE784F9 (BIGFileIndex), 0x44 debug name
  0x68  mSortKey (-1)
  0x70  entry count, 0x78 qOffset64 -> entries (0xC0)
  0x88  mState, 0x8A mMountIndex (0xFFFF), 0x8C sub-archive count, 0x90 qOffset64 -> names (32 bytes each)
  0x98  name of the .big (16 bytes)
  0xC0  entries, 24 bytes, sorted by uid: uid, offset/4, load_offset, csize, cextra, usize
"""
import os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "server", "LocalServer", "LocalServer", "tools"))
from symhash import sym

ALIGN = 0x1000


class SourceEntry:
    """One file stored in an existing archive: where its bytes are and its index fields."""

    def __init__(self, uid, big_path, off4, load_off, csize, cextra, usize, label=""):
        self.uid, self.big_path, self.off4 = uid, big_path, off4
        self.load_off, self.csize, self.cextra, self.usize = load_off, csize, cextra, usize
        self.label = label

    data = None   # set by MemoryEntry

    @property
    def compressed(self):
        return self.csize != 0 and self.csize != self.usize

    @property
    def stored_len(self):
        # compressed data starts (load_off & 0xFFF) bytes into its first page
        return ((self.load_off & 0xFFF) + self.csize) if self.compressed else self.usize


class MemoryEntry(SourceEntry):
    """A file whose (converted) bytes are in memory; stored uncompressed, like the
    uncompressed entries of the original archives (load_off 0, csize 0)."""

    def __init__(self, uid, data, label=""):
        SourceEntry.__init__(self, uid, None, 0, 0, 0, 0, len(data), label)
        self.data = data


def write_archive(out_dir, name, entries, log=print):
    if len(name) >= 16:
        raise ValueError("archive name must be shorter than 16 characters")
    entries = sorted({e.uid: e for e in entries}.values(), key=lambda e: e.uid)
    big_path = os.path.join(out_dir, name + ".big")
    tmp = big_path + ".tmp"
    rows = []
    handles = {}
    try:
        with open(tmp, "wb") as out:
            pos = 0
            for i, e in enumerate(entries):
                rows.append(struct.pack("<6I", e.uid, pos // 4, e.load_off, e.csize, e.cextra, e.usize))
                n = e.stored_len
                if e.data is not None:
                    out.write(e.data)
                elif n:
                    src = handles.get(e.big_path) or handles.setdefault(e.big_path, open(e.big_path, "rb"))
                    src.seek(e.off4 * 4)
                    left = n
                    while left:
                        chunk = src.read(min(left, 1 << 24))
                        if not chunk:
                            raise IOError("short read in %s for %s" % (e.big_path, e.label or hex(e.uid)))
                        out.write(chunk)
                        left -= len(chunk)
                pad = (-n) % ALIGN
                out.write(b"\0" * pad)
                pos += n + pad
                if log and (i + 1) % 200 == 0:
                    log("  %d / %d entries, %.0f MB" % (i + 1, len(entries), pos / 2**20))
    finally:
        for h in handles.values():
            h.close()

    count = len(entries)
    body = bytearray(0xC0)
    struct.pack_into("<I", body, 0x28, sym(name))
    struct.pack_into("<I", body, 0x40, 0x2AE784F9)
    body[0x44:0x44 + len(name)] = name.encode("ascii")
    struct.pack_into("<q", body, 0x68, -1)
    struct.pack_into("<I", body, 0x70, count)
    struct.pack_into("<q", body, 0x78, 0xC0 - 0x78)
    struct.pack_into("<HHI", body, 0x88, 0, 0xFFFF, 0)
    struct.pack_into("<q", body, 0x90, 0xC0 + 24 * count - 0x90)
    body[0x98:0x98 + len(name)] = name.encode("ascii")
    bix = bytes(body) + b"".join(rows)
    struct.pack_into("<IIII", body, 0, 0x2C5C40A8, len(bix) - 16, len(bix) - 16, 0)
    bix = bytes(body) + b"".join(rows)

    os.replace(tmp, big_path)
    with open(os.path.join(out_dir, name + ".bix"), "wb") as f:
        f.write(bix)
    return big_path, count
