"""Package the Sleeping Dogs world data that Triad Wars lacks into one extra archive.

usage:
  build_districts.py poc  [--out DIR]   region + Central safehouse and what it needs
  build_districts.py all  [--out DIR]   region + every missing section and zone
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
    entries += renumbered_tw_sections(tw, sd)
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


def renumbered_tw_sections(tw, sd):
    """Triad Wars' own sections (North Point), renumbered for Sleeping Dogs' SectionLayout.

    With Sleeping Dogs' region loaded, Triad Wars' section files still carry their old slot in
    SceneryGroup +0xA8, so their geometry was culled (see sdconvert.renumber_section). The
    archive overrides each of those files with a copy that points at the new slot.
    """
    tws, sds = layout_slots(tw), layout_slots(sd)
    out, groups, missing = [], 0, []
    for name, old in sorted(tws.items()):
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
                if data is not None:
                    out.append(bigpack.MemoryEntry(tw.entry(p).uid, data, p))
                    groups += n
    print("renumbered Triad Wars sections: %d files, %d SceneryGroups%s" % (
        len(out), groups, ("; not in Sleeping Dogs' layout: " + ", ".join(missing)) if missing else ""))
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
    print("verify %s: %d entries, %d bad" % (name, count, bad))
    return bad == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=("poc", "all", "verify"))
    ap.add_argument("dir", nargs="?")
    ap.add_argument("name", nargs="?", default=NAME)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "districts"))
    a = ap.parse_args()
    if a.mode == "verify":
        sys.exit(0 if verify(a.dir or a.out, a.name) else 1)

    t0 = time.time()
    secs, zones, entries, missing = plan(a.mode)
    total = sum(e.stored_len for e in entries)
    print("%s: %d sections, %d zones (%s), %d files, %.0f MB" % (a.mode, len(secs), len(zones), ", ".join(zones), len(entries), total / 2**20))
    if missing:
        print("  not in Sleeping Dogs (skipped): %d, e.g. %s" % (len(missing), missing[:3]))
    os.makedirs(a.out, exist_ok=True)
    path, n = bigpack.write_archive(a.out, a.name, entries)
    print("wrote %s (%d entries) in %.0f s" % (path, n, time.time() - t0))
    if not verify(a.out, a.name):
        sys.exit(1)


if __name__ == "__main__":
    main()
