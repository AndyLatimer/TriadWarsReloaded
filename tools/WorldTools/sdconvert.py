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

# default-schema-scenelayer (#A190063D) differs between the games.  Sleeping
# Dogs has a Flow list; Triad Wars removed it and added five online/turf fields.
# Entries are (property type id, byte offset), keyed by qSymbol property uid.
# The schemas come from Global*.big, qPropertySet resource
# "default-schema-scenelayer" (see scenelayer.py resource TW|SD A190063D).
SD_SCENELAYER_SCHEMA = {
    0x11D0B359: (18, 0x4C), 0x1344C403: (9, 0x15), 0x1F9E655F: (2, 0x40),
    0x21D62EAE: (10, 0x48), 0x25F3EBCE: (7, 0x08), 0x2CD8F6CF: (22, 0x24),
    0x2FF0EDD0: (22, 0x18), 0x310BA6A9: (9, 0x14), 0x46C01CB1: (9, 0x11),
    0x5D5B19A1: (9, 0x10), 0x69DA2EE8: (22, 0x2C), 0x6AE0628D: (7, 0x0C),
    0x7AEC42C7: (9, 0x1C), 0x823A8949: (22, 0x34), 0x8365A613: (9, 0x12),
    0x92B74379: (7, 0x28), 0x9F4A3DFC: (7, 0x38), 0xAABF8118: (9, 0x1D),
    0xB0F06456: (25, 0x00),  # Flow (qPropertyList), removed by Triad Wars
    0xC341B0CF: (2, 0x3C), 0xCD0F66C9: (18, 0x58), 0xCE9A2507: (9, 0x16),
    0xD3DE5F5A: (7, 0x30), 0xED1027F0: (9, 0x13), 0xF8AA5984: (22, 0x20),
    0xFD09FB3E: (10, 0x44),
}

TW_SCENELAYER_SCHEMA = {
    0x11D0B359: (18, 0x48), 0x1344C403: (9, 0x0D), 0x1F9E655F: (2, 0x3C),
    0x21D62EAE: (10, 0x44), 0x25F3EBCE: (7, 0x00), 0x2CD8F6CF: (22, 0x20),
    0x2FF0EDD0: (22, 0x14), 0x310BA6A9: (9, 0x0C), 0x46C01CB1: (9, 0x09),
    0x4B36A12B: (22, 0x60),  # LayerTurfName
    0x5D5B19A1: (9, 0x08), 0x69DA2EE8: (22, 0x28), 0x6AE0628D: (7, 0x04),
    0x7AEC42C7: (9, 0x18), 0x823A8949: (22, 0x30), 0x8365A613: (9, 0x0A),
    0x877CEFAC: (9, 0x0F),   # ExcludeNavGen
    0x921946D3: (22, 0x68), # LayerActivatesForTrial
    0x92B74379: (7, 0x24), 0x9F4A3DFC: (7, 0x34), 0xAABF8118: (9, 0x19),
    0xC341B0CF: (2, 0x38), 0xCD0F66C9: (18, 0x54), 0xCE9A2507: (9, 0x10),
    0xD3DE5F5A: (7, 0x2C),
    0xE22F904E: (9, 0x0E),   # IsPersistent
    0xE405BF68: (9, 0x64),   # LayerTurfIsSideEntrance
    0xED1027F0: (9, 0x0B), 0xF8AA5984: (22, 0x1C), 0xFD09FB3E: (10, 0x40),
}

PROPERTY_SIZES = {2: 4, 7: 4, 9: 1, 10: 4, 18: 12, 22: 4, 25: 8}
SCENELAYER_SCHEMA_UID = 0xA190063D
SCENELAYER_OBJECTS_OFFSET = 0x190


def align(x, a=16):
    return (x + a - 1) & ~(a - 1)


# Chunk type uid -> inventory name (from the "<Name>Inventory" registrations in TriadWars.exe).
TYPE_NAMES = {
    0xBD226A08: "CollisionMeshBundle", 0xA0B2CC13: "CollisionInstance", 0xE7F23AEE: "SceneLayer",
    0x7480E00B: "SceneryGroup", 0x7480E00F: "LightGroup", 0x6DF963B3: "ModelData", 0xCDBFA090: "iTexture",
    0x7A971479: "Buffer", 0xF5F8516F: "Material", 0xDD3C7B19: "NavMeshData", 0x5DEB3457: "CoverData",
    0x2C81C14B: "Sidewalk", 0x89A7BDF7: "SectionEffects", 0xAEDF1081: "ImposterGroup",
    0x9F34FF46: "UIMinimapTile", 0x982456DB: "BonePalette", 0x5C66C6BD: "RigInstance",
    0x616A903F: "qReflectResource", 0x5E73CDD7: "TextureData", 0xE9453F67: "MovieResourceData",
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


def _qoffset(d, field):
    value = struct.unpack_from("<q", d, field)[0]
    return field + value if value else None


def scene_layer(d):
    """Translate a Sleeping Dogs SceneLayer's schema property set.

    Scene object property sets themselves have the same layout.  The only
    persistent layout change is the layer-level property set at mGeoInfoPropSet:
    SD's Flow list adds 0x30/0x38 bytes, while TW uses five scalar fields.  Copy
    the common schema properties by uid, remap the default-bit mask, discard the
    Flow list and move the untouched object tail to the TW offset.
    """
    if len(d) < 0x190:
        raise ConvertError("SceneLayer: resource is too small (%d bytes)" % len(d))
    objects = _qoffset(d, 0x70)
    geo = _qoffset(d, 0x78)
    if geo != 0xC0 or objects is None or objects > len(d):
        raise ConvertError("SceneLayer: unexpected geo/object offsets 0x%X/0x%X" %
                           (geo or 0, objects or 0))
    if struct.unpack_from("<I", d, geo + 0x4C)[0] != SCENELAYER_SCHEMA_UID:
        raise ConvertError("SceneLayer: unexpected schema uid")
    sd_values = _qoffset(d, geo + 0x28)
    sd_defaults = _qoffset(d, geo + 0x30)
    if sd_values is None or sd_defaults is None:
        raise ConvertError("SceneLayer: null schema values/default bits")

    # Null symbols use 0xFFFFFFFF.  All other TW-only fields are false.
    tw_values = bytearray(0x6C)
    struct.pack_into("<I", tw_values, 0x60, 0xFFFFFFFF)  # LayerTurfName
    struct.pack_into("<I", tw_values, 0x68, 0xFFFFFFFF)  # LayerActivatesForTrial
    common = set(SD_SCENELAYER_SCHEMA) & set(TW_SCENELAYER_SCHEMA)
    for name_uid in common:
        sd_type, sd_offset = SD_SCENELAYER_SCHEMA[name_uid]
        tw_type, tw_offset = TW_SCENELAYER_SCHEMA[name_uid]
        if sd_type != tw_type:
            raise ConvertError("SceneLayer: property #%08X changed type" % name_uid)
        size = PROPERTY_SIZES[sd_type]
        tw_values[tw_offset:tw_offset + size] = d[sd_values + sd_offset:sd_values + sd_offset + size]

    # qPropertySet default bits are indexed by the schema's uid-sorted property
    # descriptors.  Preserve common bits, mark the five new TW values default.
    sd_mask = struct.unpack_from("<I", d, sd_defaults)[0]
    sd_order = sorted(SD_SCENELAYER_SCHEMA)
    tw_order = sorted(TW_SCENELAYER_SCHEMA)
    tw_mask = 0
    for tw_index, name_uid in enumerate(tw_order):
        if name_uid not in SD_SCENELAYER_SCHEMA:
            is_default = True
        else:
            is_default = bool(sd_mask & (1 << sd_order.index(name_uid)))
        if is_default:
            tw_mask |= 1 << tw_index
    # Unused high bits are set in both games' serialized default masks.
    tw_mask |= (0xFFFFFFFF << len(tw_order)) & 0xFFFFFFFF

    # Keep the fixed SceneLayer and qPropertySet headers.  The schema values
    # always begin at 0x120 and the translated block ends at 0x18C; align the
    # object pointer array to 0x190.  Every qOffset64 in the copied object tail
    # remains valid because field and target move by the same delta.
    out = bytearray(d[:0x120])
    struct.pack_into("<q", out, 0x70, SCENELAYER_OBJECTS_OFFSET - 0x70)
    # SD marks the property set with FLAG_COMPONENT_SCHEMA; TW does not.
    flags = struct.unpack_from("<I", out, geo)[0] & ~0x00400000
    struct.pack_into("<I", out, geo, flags)
    struct.pack_into("<I", out, sd_defaults, tw_mask)
    out += tw_values
    out += bytes(SCENELAYER_OBJECTS_OFFSET - len(out))
    out += d[objects:]
    return bytes(out)


CONVERTERS = {
    0xBD226A08: ("CollisionPackfile", collision_packfile),
    0xE7F23AEE: ("SceneLayer", scene_layer),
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
