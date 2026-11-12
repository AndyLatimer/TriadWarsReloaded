"""Convert Sleeping Dogs DE resource files (.perm.bin / .temp.bin) to the Triad Wars 1.6.0.0 layout.

Both games store resources as a flat list of chunks:
    u32 type uid, u32 chunk size (after this header), u32 data size, u32 data offset (after this header)
followed by the data, which starts with a 0x58-byte qResourceData header (name uid at +0x18,
debug name at +0x34). Pointers inside a resource are self-relative (qOffset64), so a chunk can
be rebuilt and resized without touching the others; chunk data stays 16-byte aligned.

Some resource classes gained fields between the two engines. Each converter below rewrites one
type, from the layout read in Sleeping Dogs' data to the one Triad Wars' loader expects (found by
disassembly and checked against Triad Wars' own copy of the same North Point sections).

    python sdconvert.py FILE...   report what would change in local files (debug)
"""
import struct

HAVOK_MAGIC = struct.pack("<II", 0x57E0E057, 0x10C0C010)
SHIFT_UNIT = 128


def align(x, a=16):
    return (x + a - 1) & ~(a - 1)


# Chunk type uid -> inventory name (from the "<Name>Inventory" registrations in TriadWars.exe).
TYPE_NAMES = {
    0xBD226A08: "CollisionMeshBundle", 0xA0B2CC13: "CollisionInstance", 0xE7F23AEE: "SceneLayer",
    0x7480E00B: "SceneryGroup", 0x7480E00F: "LightGroup", 0x6DF963B3: "ModelData", 0xCDBFA090: "iTexture",
    0x7A971479: "Buffer", 0xF5F8516F: "Material", 0xDD3C7B19: "NavMeshData", 0x5DEB3457: "CoverData",
    0x2C81C14B: "Sidewalk", 0x89A7BDF7: "SectionEffects", 0xAEDF1081: "ImposterGroup",
    0x9F34FF46: "UIMinimapTile", 0x982456DB: "BonePalette", 0x5C66C6BD: "RigInstance",
    0xBDE53ECA: "ParkourContainer", 0xC31501A5: "ParkourInstance", 0xD53B5BAC: "ReflectionGroup",
    0xAF015A94: "StateBlock", 0x00000000: "(padding)",
}


class ConvertError(Exception):
    pass


def collision_packfile(d):
    """UFG::CollisionPackfile (0xBD226A08).

    Sleeping Dogs: +0x58 u32 count, +0x5C u32 size, runtime pointers up to 0x88, u16[count] at 0x88.
    Triad Wars:    +0x58 u32 flags (new), +0x5C count, +0x60 size, runtime pointers up to 0x90,
                   u16[count] at 0x90.
    In both, u64[count] (runtime) follows the u16 array and the Havok packfiles start at the next
    16-byte boundary; their bytes are identical (both engines use hk_2013.2.0-r1, same classes).
    TriadWars.exe+0xAC860 reads the old layout as count = size and crashes on a null pointer.
    """
    count, size = struct.unpack_from("<II", d, 0x58)
    old_pk = align(0x88 + 10 * count)
    if d[old_pk:old_pk + 8] != HAVOK_MAGIC:
        raise ConvertError("CollisionPackfile: no Havok packfile at 0x%X (count %d)" % (old_pk, count))
    hdr = bytearray(d[:0x58]) + struct.pack("<III", 0, count, size)
    hdr += bytes(0x90 - len(hdr))
    hdr += d[0x88:0x88 + 2 * count] + bytes(8 * count)
    hdr += bytes(align(len(hdr)) - len(hdr))
    return bytes(hdr) + d[old_pk:]


CONVERTERS = {
    0xBD226A08: ("CollisionPackfile", collision_packfile),
}


def renumber_section(buf, old, new):
    """Point a section file's SceneryGroups (0x7480E00B) at another SectionLayout slot.

    SceneryGroup +0xA8 holds (u16 section index, u16 vis index) of the section the file
    belongs to, as numbered by the Region.perm.bin it was exported with. Triad Wars' own
    North Point files carry Triad Wars' numbering; once Sleeping Dogs' region is loaded the
    renderer looks that number up in the new layout and culls the section's geometry (the
    walls and floors of the North Point interiors disappeared). Returns new bytes or None.
    """
    out = bytearray(buf)
    old_b, new_b = struct.pack("<HH", *old), struct.pack("<HH", *new)
    n = 0
    for o, uid, csize, dsize, doff in iter_chunks(buf):
        if uid == 0x7480E00B:
            a = o + 16 + doff + 0xA8
            if buf[a:a + 4] != old_b:
                raise ConvertError("SceneryGroup at 0x%X: index %r, expected %r" % (o, buf[a:a + 4].hex(), old_b.hex()))
            out[a:a + 4] = new_b
            n += 1
    return (bytes(out) if n and old != new else None), n


def iter_chunks(buf):
    o = 0
    while o + 16 <= len(buf):
        uid, csize, dsize, doff = struct.unpack_from("<IIII", buf, o)
        if o + 16 + csize > len(buf):
            raise ConvertError("chunk at 0x%X runs past the end of the file" % o)
        yield o, uid, csize, dsize, doff
        o += 16 + csize
    if o != len(buf):
        raise ConvertError("%d trailing bytes after the last chunk" % (len(buf) - o))


def convert(buf):
    """Return (new bytes or None if nothing changed, {type name: count})."""
    out = []
    changed = {}
    for o, uid, csize, dsize, doff in iter_chunks(buf):
        conv = CONVERTERS.get(uid)
        if not conv:
            out.append(buf[o:o + 16 + csize])
            continue
        name, fn = conv
        start = o + 16 + doff
        data = fn(buf[start:start + dsize])
        body = buf[o + 16:start] + data
        # Chunks do not always end on a 16-byte boundary: the next chunk's data offset or a
        # uid-0 padding chunk realigns it. Growing by a multiple of SHIFT_UNIT keeps every
        # later chunk at the alignment it had (all types need 16, one shows 32).
        body += bytes((csize - len(body)) % SHIFT_UNIT)
        out.append(struct.pack("<IIII", uid, len(body), len(data), doff) + body)
        changed[name] = changed.get(name, 0) + 1
    if not changed:
        return None, changed
    return b"".join(out), changed


if __name__ == "__main__":
    import sys
    for p in sys.argv[1:]:
        new, info = convert(open(p, "rb").read())
        print(p, info or "unchanged", "" if new is None else "-> %d bytes" % len(new))
