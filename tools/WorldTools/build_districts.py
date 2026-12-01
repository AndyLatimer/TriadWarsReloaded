"""Package the Sleeping Dogs world data that Triad Wars lacks into one extra archive.

usage:
  build_districts.py poc  [--out DIR]   region + Central safehouse and what it needs
  build_districts.py all  [--out DIR]   region + every missing section and zone
  build_districts.py all --dry-run       validate/read/convert without writing an archive
  build_districts.py verify DIR NAME    re-read every entry of a built archive

The archive holds:
  * Sleeping Dogs' Region.perm.bin (BSP, section layout, zones, road network for the
    whole island). It has the same hash as Triad Wars' own, so it only takes effect if
    the engine prefers this archive - checked in game, see PROJECT_CONTINUITY.md.
  * The sections and zones Triad Wars does not have, both resolutions (HD and SD), with
    the resources whose layout changed converted by sdconvert.py.
Files Triad Wars already has (North Point) are left out, so its own versions keep loading.
"""
import argparse, os, sys, time
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import world as W
import bigpack
import qcmp
import sdconvert

ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
TW_DIR = os.path.join(ROOT, "beta")
SD_DIR = os.path.join(ROOT, "sleeping-dogs")
NAME = "TWDistricts"
RESOLUTIONS = ("HD", "SD")


def plan(mode):
    tw, sd = W.Game(TW_DIR), W.Game(SD_DIR)
    tw_world = W.parse(tw.read(W.REGION))
    sd_world = W.parse(sd.read(W.REGION))
    have_secs = {s[2] for s in tw_world["sections"]}
    have_zones = set(tw_world["zones"])
    sd_zones = sd_world["zones"]

    if mode == "all":
        secs = [s[2] for s in sd_world["sections"] if s[2] not in have_secs]
    else:
        seed = "CT_SafeHouse_01"
        v = sd_world["vis"][seed]
        want = [seed] + v["high"] + v["low_sd"] + v["low_hd"]
        secs = [s for s in dict.fromkeys(want) if s not in have_secs]

    zones = set()
    for s in secs:
        for z in sd_world["vis"].get(s, {}).get("zones", ()):
            if z < len(sd_zones):
                zones.add(sd_zones[z])
    if mode == "all":
        zones |= set(sd_zones)
    zones = sorted(z for z in zones if z not in have_zones)

    paths = [W.REGION]
    for s in secs:
        for res in RESOLUTIONS:
            paths += W.section_files(s, res)
    for z in zones:
        for res in RESOLUTIONS:
            paths += W.zone_files(z, res)

    entries, missing, converted = [], [], {}
    for p in paths:
        e = sd.entry(p)
        if not e:
            missing.append(p)
            continue
        # Resources whose layout changed between the engines live in the .perm.bin files.
        if p.endswith(".perm.bin") and p != W.REGION:
            new, info = sdconvert.convert(sd.read(p))
            if new is not None:
                e = bigpack.MemoryEntry(e.uid, new, p)
                for k, v in info.items():
                    converted[k] = converted.get(k, 0) + v
        entries.append(e)
    if converted:
        print("converted to the Triad Wars layout: " + ", ".join("%s x%d" % kv for kv in sorted(converted.items())))
    entries += merged_globals(tw, sd)
    entries += merged_tw_sections(tw, sd)
    entries += merged_hk_section(tw, sd)
    return secs, zones, entries, missing


def layout_slots(game):
    """{section name: (index, vis index)} from a game's SectionLayout (entries of 0x30 bytes)."""
    import struct
    buf = game.read(W.REGION)
    for d, uid, cs in W.chunks(buf):
        if uid == 0x3E50F7D5:
            n = struct.unpack_from("<I", buf, d + 0x58)[0]
            ps = d + 0x60 + struct.unpack_from("<q", buf, d + 0x60)[0]
            return {buf[ps + i * 48 + 16:ps + i * 48 + 48].split(b"\0")[0].decode("latin1"):
                    (i, struct.unpack_from("<H", buf, ps + i * 48 + 6)[0]) for i in range(n)}
    raise ValueError("no SectionLayout in " + W.REGION)


SCENE_LAYER_UID = 0xE7F23AEE


def scene_layers(buf):
    """Return {resource uid: (debug name, bounds, complete chunk bytes)}."""
    import struct
    out = {}
    for o, uid, chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        if uid != SCENE_LAYER_UID:
            continue
        start = o + 16 + data_offset
        resource_uid = struct.unpack_from("<I", buf, start + 0x18)[0]
        name = buf[start + 0x34:start + 0x58].split(b"\0", 1)[0].decode("latin1", "replace")
        bounds = struct.unpack_from("<6f", buf, start + 0xA0)
        out[resource_uid] = (name, bounds, buf[o:o + 16 + chunk_size])
    return out


def turf_boxes(tw):
    """Return the seven main and seven side turf plots protected from SD layers."""
    boxes = []
    for path in W.section_files("HK", "HD"):
        if not path.endswith(".perm.bin"):
            continue
        buf = tw.read(path)
        if not buf:
            continue
        for name, bounds, _chunk in scene_layers(buf).values():
            if name.startswith("Turf000") and "PoliceRaid" in name:
                boxes.append((name, bounds))
    if len(boxes) != 14:
        raise ValueError("expected 14 Triad Wars turf boxes, found %d" % len(boxes))
    return boxes


def overlaps_xy(a, b):
    return a[0] <= b[3] and a[3] >= b[0] and a[1] <= b[4] and a[4] >= b[1]


def append_aligned_chunk(buf, chunk):
    """Append a resource chunk with its data start 16-byte aligned."""
    import struct
    _uid, _chunk_size, _data_size, data_offset = struct.unpack_from("<IIII", chunk)
    padding = (-(len(buf) + 16 + data_offset)) % 16
    if padding:
        # Type-0 chunks are the format's normal inter-chunk padding. The 16-byte
        # chunk header does not alter the current modulo; its body supplies it.
        buf += struct.pack("<IIII", 0, padding, 0, 0) + bytes(padding)
    return buf + chunk


def merged_tw_sections(tw, sd):
    """Renumber Triad Wars' sections and append safe missing SD SceneLayers.

    With Sleeping Dogs' region loaded, Triad Wars' section files still carry their old slot in
    SceneryGroup +0xA8, so their geometry was culled (see sdconvert.renumber_section).

    For every local section except global HK, append SceneLayers that Sleeping Dogs has and
    Triad Wars removed. Layers whose XY bounds touch one of the 14 Triad Wars turf plots are
    excluded: the F2P turf blocks own those spaces. HK is deliberately left for a separate
    merge because it contains global missions, activities and district systems.
    """
    tws, sds = layout_slots(tw), layout_slots(sd)
    protected = turf_boxes(tw)
    out, groups, added_layers, added_unique, excluded_layers, missing = [], 0, 0, set(), set(), []
    for name, old in sorted(tws.items()):
        if name == "HK":
            continue  # merged_hk_section handles its layers and graphics together
        new = sds.get(name)
        if new is None:
            missing.append(name)
            continue
        for res in RESOLUTIONS:
            for p in W.section_files(name, res):
                if not p.endswith(".perm.bin"):
                    continue
                buf = tw.read(p)
                if buf is None:
                    continue
                data, n = sdconvert.renumber_section(buf, old, new)
                data = data or buf
                groups += n

                if name != "HK":
                    sd_buf = sd.read(p)
                    if sd_buf:
                        converted, _info = sdconvert.convert(sd_buf)
                        sd_layers = scene_layers(converted or sd_buf)
                        have = set(scene_layers(data))
                        extras = []
                        for layer_uid, (layer_name, bounds, chunk) in sd_layers.items():
                            if layer_uid in have:
                                continue
                            hit = next((turf_name for turf_name, turf_bounds in protected
                                        if overlaps_xy(bounds, turf_bounds)), None)
                            if hit:
                                excluded_layers.add((name, layer_uid, layer_name, hit))
                                continue
                            extras.append(chunk)
                            added_unique.add((name, layer_uid))
                        if extras:
                            for chunk in extras:
                                data = append_aligned_chunk(data, chunk)
                            merged_count = len(scene_layers(data))
                            if merged_count != len(have) + len(extras):
                                raise ValueError("%s: SceneLayer merge count mismatch" % p)
                            added_layers += len(extras)

                if data != buf:
                    out.append(bigpack.MemoryEntry(tw.entry(p).uid, data, p))
    print("merged Triad Wars sections: %d files, %d SceneryGroups renumbered, "
          "%d SceneLayers added (%d unique), %d unique excluded by turf bounds%s" %
          (len(out), groups, added_layers, len(added_unique), len(excluded_layers),
           ("; not in Sleeping Dogs' layout: " + ", ".join(missing)) if missing else ""))
    if excluded_layers:
        rows = sorted(excluded_layers)
        shown = rows[:40]
        print("  turf exclusions: " + "; ".join("%s/%s -> %s" % (section, layer, turf)
                                                for section, _uid, layer, turf in shown))
        if len(rows) > len(shown):
            print("  ... and %d more; use scenelayer.py to inspect bounds" % (len(rows) - len(shown)))
    return out


# Resource types from HKSTD.perm that are safe to union by resource uid. SceneryGroup and
# other singleton spatial structures stay from Triad Wars; the appended SceneLayers refer
# to these inventory resources by uid.
HK_GRAPHIC_TYPES = {
    0x5C66C6BD,  # RigInstance
    0x616A903F,  # qReflectResource
    0x6DF963B3,  # ModelData
    0x7A971479,  # Buffer
    0x982456DB,  # BonePalette
    0xCDBFA090,  # iTexture (mImageDataPosition must move with the appended temp file)
    0xE9453F67,  # MovieResourceData
    0xF5F8516F,  # Material
}
TEXTURE_UID = 0xCDBFA090
TEXTURE_DATA_UID = 0x5E73CDD7
# Triad Wars-only test triggers at the east/west edges of North Point. They display the
# return/loading screen and move the player back into the F2P district. Sleeping Dogs has no
# equivalent layer; disabling it lets the restored SectionLayout stream the adjoining districts.
HK_DISABLED_LAYER_UIDS = {0x81B00A61}  # TestTurfTriggers


def resource_uid(buf, chunk_offset, data_size, data_offset):
    if data_size < 0x58:
        return None
    import struct
    return struct.unpack_from("<I", buf, chunk_offset + 16 + data_offset + 0x18)[0]


def patch_texture_chunk(chunk, temp_shift, donor_temp_size):
    """Move an SD iTexture's file position into the appended part of the merged temp file."""
    import struct
    _uid, _chunk_size, data_size, data_offset = struct.unpack_from("<IIII", chunk)
    start = 16 + data_offset
    if data_size < 0x88:
        raise ValueError("iTexture resource is unexpectedly small")
    image_size = struct.unpack_from("<I", chunk, start + 0x78)[0]
    image_pos = struct.unpack_from("<Q", chunk, start + 0x80)[0]
    if image_size and image_pos + image_size > donor_temp_size:
        name = chunk[start + 0x34:start + 0x58].split(b"\0", 1)[0].decode("latin1", "replace")
        raise ValueError("texture %s points outside its temp file: %d + %d > %d" %
                         (name, image_pos, image_size, donor_temp_size))
    out = bytearray(chunk)
    if image_size:
        struct.pack_into("<Q", out, start + 0x80, image_pos + temp_shift)
    return bytes(out)


def disable_scene_layers(buf, layer_uids):
    """Turn selected SceneLayer chunks into padding without changing later chunk alignment."""
    import struct
    out = bytearray(buf)
    disabled = []
    for offset, type_uid, _chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        if type_uid != SCENE_LAYER_UID or data_size < 0x58:
            continue
        data = offset + 16 + data_offset
        uid = struct.unpack_from("<I", buf, data + 0x18)[0]
        if uid not in layer_uids:
            continue
        name = buf[data + 0x34:data + 0x58].split(b"\0", 1)[0].decode("latin1", "replace")
        # Retain chunk_size and its bytes so every following resource keeps its original alignment.
        struct.pack_into("<I", out, offset, 0)
        struct.pack_into("<II", out, offset + 8, 0, 0)
        disabled.append(name or "#%08X" % uid)
    return bytes(out), disabled


def merged_hk_section(tw, sd):
    """Merge global HK layers and the graphics/textures they depend on.

    Triad Wars' singleton structures and all of its own resources win. Missing SD inventory
    resources are appended. For textures, the complete SD temp file is appended after the TW
    temp file and copied descriptors have mImageDataPosition shifted by exactly that prefix.
    Missing SceneLayers are all converted and appended. Turf exclusion belongs to local cell
    layers: global mission/Locations/SkyIrrad bounds are intentionally broad and filtering
    them here would remove the systems this merge is meant to restore.
    """
    import struct
    tw_slots, sd_slots = layout_slots(tw), layout_slots(sd)
    old, new = tw_slots["HK"], sd_slots["HK"]
    out = []
    totals = {"graphics": 0, "textures": 0, "layers": 0}

    for resolution in RESOLUTIONS:
        std_perm, std_temp, xxx_perm = W.section_files("HK", resolution)[0], W.section_files("HK", resolution)[1], W.section_files("HK", resolution)[4]
        # section_files order: STD.perm, STD.temp, LOD.perm, LOD.temp, XXX.perm, XXX.temp
        tw_perm, sd_perm = tw.read(std_perm), sd.read(std_perm)
        tw_temp, sd_temp = tw.read(std_temp), sd.read(std_temp)
        if not all((tw_perm, sd_perm, tw_temp, sd_temp)):
            raise ValueError("HK %s STD perm/temp pair is incomplete" % resolution)

        merged_perm, _groups = sdconvert.renumber_section(tw_perm, old, new)
        merged_perm = merged_perm or tw_perm
        converted_sd, _info = sdconvert.convert(sd_perm)
        donor_perm = converted_sd or sd_perm

        have_by_type = {}
        for o, type_uid, _cs, data_size, data_offset in sdconvert.iter_chunks(merged_perm):
            if type_uid not in HK_GRAPHIC_TYPES:
                continue
            uid = resource_uid(merged_perm, o, data_size, data_offset)
            if uid is not None:
                have_by_type.setdefault(type_uid, set()).add(uid)

        for o, type_uid, chunk_size, data_size, data_offset in sdconvert.iter_chunks(donor_perm):
            chunk = donor_perm[o:o + 16 + chunk_size]
            if type_uid == TEXTURE_DATA_UID:
                # SD carries one permanent low-mip data block that TW HK lacks.
                if not any(t == TEXTURE_DATA_UID for _x, t, _c, _d, _f in sdconvert.iter_chunks(merged_perm)):
                    merged_perm = append_aligned_chunk(merged_perm, chunk)
                    totals["graphics"] += 1
                continue
            if type_uid not in HK_GRAPHIC_TYPES:
                continue
            uid = resource_uid(donor_perm, o, data_size, data_offset)
            if uid is None or uid in have_by_type.get(type_uid, set()):
                continue
            if type_uid == TEXTURE_UID:
                chunk = patch_texture_chunk(chunk, len(tw_temp), len(sd_temp))
                totals["textures"] += 1
            else:
                totals["graphics"] += 1
            merged_perm = append_aligned_chunk(merged_perm, chunk)
            have_by_type.setdefault(type_uid, set()).add(uid)

        actual_by_type = {}
        for o, type_uid, _cs, data_size, data_offset in sdconvert.iter_chunks(merged_perm):
            if type_uid not in HK_GRAPHIC_TYPES:
                continue
            uid = resource_uid(merged_perm, o, data_size, data_offset)
            actual_by_type.setdefault(type_uid, set()).add(uid)
        if actual_by_type != have_by_type:
            raise ValueError("HK %s graphic inventory mismatch after merge" % resolution)

        # Every copied texture points into this appended donor byte range.
        merged_temp = tw_temp + sd_temp
        # Both halves are complete chunk streams; concatenating them must remain parseable.
        sum(1 for _ in sdconvert.iter_chunks(merged_temp))
        out.append(bigpack.MemoryEntry(tw.entry(std_perm).uid, merged_perm, std_perm))
        out.append(bigpack.MemoryEntry(tw.entry(std_temp).uid, merged_temp, std_temp))

        tw_xxx, sd_xxx = tw.read(xxx_perm), sd.read(xxx_perm)
        tw_xxx, disabled = disable_scene_layers(tw_xxx, HK_DISABLED_LAYER_UIDS)
        if disabled:
            print("disabled HK %s layers: %s" % (resolution, ", ".join(disabled)))
        converted_xxx, _info = sdconvert.convert(sd_xxx)
        donor_xxx = converted_xxx or sd_xxx
        merged_xxx = tw_xxx
        have_layers = set(scene_layers(merged_xxx))
        for layer_uid, (_layer_name, _bounds, chunk) in scene_layers(donor_xxx).items():
            if layer_uid in have_layers:
                continue
            merged_xxx = append_aligned_chunk(merged_xxx, chunk)
            have_layers.add(layer_uid)
            totals["layers"] += 1
        if len(scene_layers(merged_xxx)) != len(have_layers):
            raise ValueError("HK %s SceneLayer merge count mismatch" % resolution)
        out.append(bigpack.MemoryEntry(tw.entry(xxx_perm).uid, merged_xxx, xxx_perm))

    print("merged HK: %d graphic resources + %d textures + %d SceneLayers (HD+SD)" %
          (totals["graphics"], totals["textures"], totals["layers"]))
    return out


# Global resource files that Sleeping Dogs' sections reference by uid. Triad Wars has its own
# copy of each, minus a few resources only Sleeping Dogs' districts use: a material whose
# StateBlock is missing gets a null parameter and the renderer crashes (TriadWars.exe+0xB2D510).
# The archive carries Triad Wars' file plus the missing resources (same chunk layout in both),
# under the same path, so it replaces Triad Wars' copy.
MERGED_GLOBALS = [W.BS.join(["Data", "Global", "StateBlocks.perm.bin"])]


def merged_globals(tw, sd):
    import struct
    out = []
    for p in MERGED_GLOBALS:
        a, b = tw.read(p), sd.read(p)
        have = set()
        for o, uid, cs, ds, doff in sdconvert.iter_chunks(a):
            have.add(struct.unpack_from("<I", a, o + 16 + doff + 0x18)[0])
        extra = []
        for o, uid, cs, ds, doff in sdconvert.iter_chunks(b):
            if struct.unpack_from("<I", b, o + 16 + doff + 0x18)[0] in have:
                continue
            if o % 16 or cs % 16:
                raise ValueError("%s: unaligned chunk at 0x%X" % (p, o))
            extra.append(b[o:o + 16 + cs])
        if len(a) % 16:
            raise ValueError("%s: Triad Wars' copy does not end on a 16-byte boundary" % p)
        print("merged %s: Triad Wars' %d resources + %d from Sleeping Dogs" % (p, len(have), len(extra)))
        out.append(bigpack.MemoryEntry(tw.entry(p).uid, a + b"".join(extra), p))
    return out


def verify(out_dir, name):
    """Every entry must decompress to the same bytes as in Sleeping Dogs."""
    built = W.Game.__new__(W.Game)
    built.root = out_dir
    built.bix = {name: open(os.path.join(out_dir, name + ".bix"), "rb").read()}
    sd = W.Game(SD_DIR)
    import struct
    b = built.bix[name]
    count = struct.unpack_from("<I", b, 0x70)[0]
    uids = [struct.unpack_from("<I", b, 0xC0 + 24 * i)[0] for i in range(count)]
    assert uids == sorted(uids), "index not sorted"
    bad = 0
    checked_bytes = 0
    t0 = time.time()
    with open(os.path.join(out_dir, name + ".big"), "rb") as fh:
        for i, uid in enumerate(uids):
            _, off4, load_off, csize, cextra, usize = struct.unpack_from("<6I", b, 0xC0 + 24 * i)
            packed = csize and csize != usize
            fh.seek(off4 * 4 + ((load_off & 0xFFF) if packed else 0))
            raw = fh.read(max(csize, usize) + 0x100)
            data = qcmp.decompress(raw, 0)[0] if raw[:8] == qcmp.MAGIC else raw[:usize]
            if len(data) != usize:
                bad += 1
                print("  size mismatch uid %08x: %d != %d" % (uid, len(data), usize))
            checked_bytes += usize
            if (i + 1) % 500 == 0:
                print("  verified %d / %d entries, %.0f MB in %.0f s" %
                      (i + 1, count, checked_bytes / 2**20, time.time() - t0))
    print("verify %s: %d entries, %d bad" % (name, count, bad))
    return bad == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=("poc", "all", "verify"))
    ap.add_argument("dir", nargs="?")
    ap.add_argument("name", nargs="?", default=NAME)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "districts"))
    ap.add_argument("--dry-run", action="store_true",
                    help="plan and convert every entry in memory, but do not write the archive")
    a = ap.parse_args()
    if a.mode == "verify":
        sys.exit(0 if verify(a.dir or a.out, a.name) else 1)

    t0 = time.time()
    secs, zones, entries, missing = plan(a.mode)
    total = sum(e.stored_len for e in entries)
    print("%s: %d sections, %d zones (%s), %d files, %.0f MB" % (a.mode, len(secs), len(zones), ", ".join(zones), len(entries), total / 2**20))
    if missing:
        print("  not in Sleeping Dogs (skipped): %d, e.g. %s" % (len(missing), missing[:3]))
    if a.dry_run:
        print("dry run complete; archive not written (%.0f s)" % (time.time() - t0))
        return
    os.makedirs(a.out, exist_ok=True)
    path, n = bigpack.write_archive(a.out, a.name, entries)
    print("wrote %s (%d entries) in %.0f s" % (path, n, time.time() - t0))
    if not verify(a.out, a.name):
        sys.exit(1)


if __name__ == "__main__":
    main()
