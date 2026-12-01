"""Inspect SceneLayer resources shared by Triad Wars and Sleeping Dogs DE.

This is a reverse-engineering aid for the SceneLayer converter.  It deliberately
reads the games' archives in place and never writes game data.

Usage:
    python scenelayer.py inventory [LIMIT]
    python scenelayer.py compare LAYER_NAME [SECTION_NAME]
    python scenelayer.py section SECTION_NAME
    python scenelayer.py objects SECTION_NAME [LAYER_FILTER]
    python scenelayer.py objects TW|SD SECTION_NAME [LAYER_FILTER]
    python scenelayer.py hash NAME [NAME...]
    python scenelayer.py resolve HEX_HASH [HEX_HASH...]
    python scenelayer.py resource TW|SD HEX_HASH [ARCHIVE_PREFIX]
    python scenelayer.py validate SECTION_NAME [LAYER_FILTER]
    python scenelayer.py missing [REGEX]
    python scenelayer.py list TW|SD SECTION_NAME [REGEX]
    python scenelayer.py find TW|SD REGEX
    python scenelayer.py resources SECTION_NAME
    python scenelayer.py materialrefs SECTION_NAME
    python scenelayer.py layout SECTION_NAME
"""
import collections
import difflib
import glob
import hashlib
import os
import re
import struct
import sys

import sdconvert
import world
import qcmp

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "server", "LocalServer", "LocalServer", "tools"))
from symhash import sym


SCENE_LAYER = 0xE7F23AEE
TW_DIR = os.path.join(ROOT, "beta")
SD_DIR = os.path.join(ROOT, "sleeping-dogs")
PACKAGE_DIR = os.path.join(ROOT, "build", "districts")

PROPERTY_TYPES = (
    "int8", "int16", "int32", "int64", "int128", "uint8", "uint16",
    "uint32", "uint64", "bool", "float", "double", "string",
    "rangedFloat", "rangedUint32", "rangedInt32", "weightedList",
    "qVector2", "qVector3", "qVector4", "qMatrix44", "qResHandle",
    "qSymbol", "qSymbolUC", "qWiseSymbol", "list", "propertyset",
    "TransRot", "qTransQuat",
)


def resource_name(data):
    return data[0x34:0x58].split(b"\0", 1)[0].decode("latin1", "replace")


def scene_layers(buf):
    """Return {resource uid: (debug name, resource bytes)} for one resource file."""
    out = {}
    for offset, type_uid, _chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        if type_uid != SCENE_LAYER:
            continue
        start = offset + 16 + data_offset
        data = buf[start:start + data_size]
        uid = struct.unpack_from("<I", data, 0x18)[0]
        out[uid] = (resource_name(data), data)
    return out


def common_layers(section_names=None):
    tw = world.Game(TW_DIR)
    sd = world.Game(SD_DIR)
    sections = (section_names or
                [record[2] for record in world.parse(tw.read(world.REGION))["sections"]])
    for section in sections:
        for resolution in ("HD", "SD"):
            for path in world.section_files(section, resolution):
                if not path.endswith(".perm.bin"):
                    continue
                tw_buf, sd_buf = tw.read(path), sd.read(path)
                if not tw_buf or not sd_buf:
                    continue
                tw_layers, sd_layers = scene_layers(tw_buf), scene_layers(sd_buf)
                for uid in tw_layers.keys() & sd_layers.keys():
                    tw_name, tw_data = tw_layers[uid]
                    sd_name, sd_data = sd_layers[uid]
                    yield path, uid, tw_name or sd_name, tw_data, sd_data


def layers_in_section(game, section_name, resolution="HD"):
    """Return {(uid, debug name): (path, bytes)} without resolution duplicates."""
    out = {}
    for path in world.section_files(section_name, resolution):
        if not path.endswith(".perm.bin"):
            continue
        buf = game.read(path)
        if not buf:
            continue
        for uid, (name, data) in scene_layers(buf).items():
            out[(uid, name)] = (path, data)
    return out


def inventory(limit):
    pairs = list(common_layers())
    deltas = collections.Counter(len(sd) - len(tw) for _p, _u, _n, tw, sd in pairs)
    print("shared layers:", len(pairs))
    print("SD - TW size deltas:", deltas.most_common())
    for path, _uid, name, tw_data, sd_data in pairs[:limit]:
        print("%6d  TW=%7d SD=%7d  %-40s %s" %
              (len(sd_data) - len(tw_data), len(tw_data), len(sd_data), name, path))


def hex_rows(data, start, end):
    for offset in range(start, min(end, len(data)), 16):
        yield "%06X  %s" % (offset, data[offset:offset + 16].hex(" "))


def compare(wanted, section_name=None):
    wanted_lower = wanted.lower()
    matches = [pair for pair in common_layers([section_name] if section_name else None)
               if wanted_lower in pair[2].lower()]
    if not matches:
        raise SystemExit("no shared SceneLayer contains %r" % wanted)
    for path, uid, name, tw_data, sd_data in matches:
        print("\n%s uid=%08X TW=%d SD=%d delta=%+d\n%s" %
              (name, uid, len(tw_data), len(sd_data), len(sd_data) - len(tw_data), path))
        # The common resource header ends at 0x58.  Showing the next 0x100 bytes
        # exposes the SceneLayer arrays and their self-relative qOffset64 fields.
        tw_rows = list(hex_rows(tw_data, 0x50, min(len(tw_data), 0x400)))
        sd_rows = list(hex_rows(sd_data, 0x50, min(len(sd_data), 0x400)))
        for left, right in zip(tw_rows, sd_rows):
            print("%-62s | %s" % (left, right))
        print("matching blocks (TW, SD, bytes):")
        matcher = difflib.SequenceMatcher(None, tw_data, sd_data, autojunk=False)
        print(" ".join("%X/%X/%X" % (block.a, block.b, block.size)
                       for block in matcher.get_matching_blocks() if block.size >= 8))
        print("non-equal spans (TW start:end, SD start:end):")
        for tag, a0, a1, b0, b1 in matcher.get_opcodes():
            if tag != "equal":
                print("  %-7s %06X:%06X (%4d)  %06X:%06X (%4d)" %
                      (tag, a0, a1, a1 - a0, b0, b1, b1 - b0))


def section(name):
    pairs = list(common_layers([name]))
    if not pairs:
        raise SystemExit("no shared SceneLayers in section %r" % name)
    for path, uid, layer_name, tw_data, sd_data in pairs:
        print("%+6d  TW=%7d SD=%7d uid=%08X  %-40s %s" %
              (len(sd_data) - len(tw_data), len(tw_data), len(sd_data), uid,
               layer_name, path))


def qoffset(data, field):
    offset = struct.unpack_from("<q", data, field)[0]
    return field + offset if offset else None


def property_set(data, offset):
    """Decode the persistent (mem-image) part of a qPropertySet."""
    parents = qoffset(data, offset + 0x20)
    values = qoffset(data, offset + 0x28)
    defaults = qoffset(data, offset + 0x30)
    properties = qoffset(data, offset + 0x38)
    name, refs, parent_count = struct.unpack_from("<IHH", data, offset + 0x40)
    parent_uids = []
    if parents is not None:
        # qPropertySetHandle is 0x20 bytes; its resource name uid is at +0x18.
        parent_uids = [struct.unpack_from("<I", data, parents + i * 0x20 + 0x18)[0]
                       for i in range(parent_count)]

    value_bytes, property_count = struct.unpack_from("<HH", data, offset + 0x54)
    props = []
    if properties is not None:
        for i in range(property_count):
            packed, prop_name = struct.unpack_from("<II", data, properties + i * 8)
            props.append({
                "offset": packed & 0xFFFFFF,
                "type": packed >> 24,
                "name": prop_name,
            })
    return {
        "offset": offset,
        "flags": struct.unpack_from("<I", data, offset)[0],
        "name": name,
        "refs": refs,
        "parents": parent_uids,
        "schema": struct.unpack_from("<I", data, offset + 0x4C)[0],
        "values": values,
        "value_bytes": value_bytes,
        "defaults": defaults,
        "properties": props,
    }


def layer_objects(data):
    count = struct.unpack_from("<I", data, 0x6C)[0]
    pointers = qoffset(data, 0x70)
    if count and pointers is None:
        raise ValueError("SceneLayer has %d property sets but a null array" % count)
    out = []
    for i in range(count):
        item = pointers + i * 8
        target = qoffset(data, item)
        if target is None:
            raise ValueError("SceneLayer property-set pointer %d is null" % i)
        out.append(property_set(data, target))
    return out


def object_position(data, prop_set):
    values = prop_set["values"]
    if values is None:
        return None
    for prop in prop_set["properties"]:
        if prop["type"] == 0x14 and prop["offset"] + 0x40 <= prop_set["value_bytes"]:
            # qMatrix44 stores translation in its fourth vector.
            return struct.unpack_from("<3f", data, values + prop["offset"] + 0x30)
    return None


def dump_objects(section_name, layer_filter=""):
    needle = layer_filter.lower()
    pairs = list(common_layers([section_name]))
    if not pairs:
        raise SystemExit("no shared SceneLayers in section %r" % section_name)
    # HD and SD normally contain identical SceneLayers; show HD only to avoid
    # duplicate rows, while retaining SD as a fallback.
    seen = set()
    for path, uid, layer_name, tw_data, sd_data in pairs:
        key = (uid, layer_name)
        if key in seen or (needle and needle not in layer_name.lower()):
            continue
        seen.add(key)
        print("\n%s uid=%08X (%s)" % (layer_name, uid, path))
        for i, (tw_obj, sd_obj) in enumerate(zip(layer_objects(tw_data), layer_objects(sd_data))):
            tw_pos, sd_pos = object_position(tw_data, tw_obj), object_position(sd_data, sd_obj)
            parent = tw_obj["parents"][0] if tw_obj["parents"] else 0
            prop_desc = ", ".join("%s@%X:#%08X" %
                                  (PROPERTY_TYPES[p["type"]] if p["type"] < len(PROPERTY_TYPES)
                                   else "type%02X" % p["type"], p["offset"], p["name"])
                                  for p in tw_obj["properties"])
            pos_text = "?" if tw_pos is None else "(%.3f, %.3f, %.3f)" % tw_pos
            status = ""
            if tw_pos != sd_pos:
                status = " SD=" + ("?" if sd_pos is None else "(%.3f, %.3f, %.3f)" % sd_pos)
            print("  %3d name=#%08X parent=#%08X pos=%s%s values=%d [%s]" %
                  (i, tw_obj["name"], parent, pos_text, status,
                   tw_obj["value_bytes"], prop_desc))


def dump_game_objects(which, section_name, layer_filter=""):
    """Dump objects even when a layer exists in only one of the two games."""
    game = world.Game(TW_DIR if which.upper() == "TW" else SD_DIR)
    regex = re.compile(layer_filter, re.I) if layer_filter else None
    seen = set()
    for (uid, layer_name), (path, data) in layers_in_section(game, section_name).items():
        key = (uid, layer_name)
        if key in seen or (regex and not regex.search(layer_name)):
            continue
        seen.add(key)
        print("\n%s %s uid=%08X (%s)" % (which.upper(), layer_name, uid, path))
        for i, obj in enumerate(layer_objects(data)):
            pos = object_position(data, obj)
            parent = obj["parents"][0] if obj["parents"] else 0
            prop_desc = ", ".join("%s@%X:#%08X" %
                                  (PROPERTY_TYPES[p["type"]] if p["type"] < len(PROPERTY_TYPES)
                                   else "type%02X" % p["type"], p["offset"], p["name"])
                                  for p in obj["properties"])
            pos_text = "?" if pos is None else "(%.3f, %.3f, %.3f)" % pos
            print("  %3d name=#%08X parent=#%08X schema=#%08X pos=%s values=%d [%s]" %
                  (i, obj["name"], parent, obj["schema"], pos_text,
                   obj["value_bytes"], prop_desc))


def resolve_hashes(args):
    """Resolve selected qSymbol hashes from strings embedded in both executables."""
    targets = {int(arg, 16) for arg in args}
    found = collections.defaultdict(set)
    paths = [os.path.join(TW_DIR, "TriadWars.exe"),
             os.path.join(SD_DIR, "sdhdship.exe")]
    for path in paths:
        if not os.path.isfile(path):
            continue
        blob = open(path, "rb").read()
        strings = re.findall(rb"[A-Za-z_@][A-Za-z0-9_@?! .:/\\-]{2,100}", blob)
        for raw in strings:
            text = raw.decode("latin1")
            candidates = {text}
            candidates.update(re.findall(r"[A-Za-z_@][A-Za-z0-9_@?!]{2,80}", text))
            for candidate in candidates:
                for upper in (False, True):
                    value = sym(candidate, upper)
                    if value in targets:
                        found[value].add(candidate + (" [UC]" if upper else ""))
    for value in sorted(targets):
        names = sorted(found[value])
        print("%08X %s" % (value, ", ".join(names) if names else "?"))


def archive_files(root, prefix):
    """Yield (archive, entry index, path hash, decompressed bytes) from BIG/BIX pairs."""
    for bix_path in sorted(glob.glob(os.path.join(root, prefix + "*.bix"))):
        stem = bix_path[:-4]
        big_path = stem + ".big"
        if not os.path.isfile(big_path):
            continue
        index = open(bix_path, "rb").read()
        count = struct.unpack_from("<I", index, 0x70)[0]
        with open(big_path, "rb") as big:
            for i in range(count):
                uid, off4, load_off, compressed, _extra, unpacked = struct.unpack_from(
                    "<6I", index, 0xC0 + i * 24)
                packed = compressed and compressed != unpacked
                big.seek(off4 * 4 + ((load_off & 0xFFF) if packed else 0))
                raw = big.read(max(compressed, unpacked) + 0x100)
                data = qcmp.decompress(raw, 0)[0] if raw[:8] == qcmp.MAGIC else raw[:unpacked]
                yield os.path.basename(stem), i, uid, data


def find_resource(which, hash_text, prefix="Global"):
    root = TW_DIR if which.upper() == "TW" else SD_DIR
    wanted = int(hash_text, 16)
    found = 0
    for archive, entry_index, path_uid, data in archive_files(root, prefix):
        try:
            chunks = sdconvert.iter_chunks(data)
            for chunk_offset, type_uid, _chunk_size, data_size, data_offset in chunks:
                start = chunk_offset + 16 + data_offset
                if data_size < 0x58 or struct.unpack_from("<I", data, start + 0x18)[0] != wanted:
                    continue
                resource = data[start:start + data_size]
                print("%s entry=%d path_uid=%08X chunk=%08X size=%d name=%s" %
                      (archive, entry_index, path_uid, type_uid, data_size, resource_name(resource)))
                if type_uid == 0x5B9BF81E and data_size >= 0xC8:
                    # qPropertySetResource: qResourceData + flags/source CRC/name
                    # string, followed by its qPropertySet at +0x68.
                    ps = property_set(resource, 0x68)
                    print("  set name=#%08X schema=#%08X parents=%s values=%s bytes=%d props=%d" %
                          (ps["name"], ps["schema"],
                           ",".join("#%08X" % x for x in ps["parents"]) or "-",
                           "0x%X" % ps["values"] if ps["values"] is not None else "-",
                           ps["value_bytes"], len(ps["properties"])))
                    for prop in ps["properties"]:
                        type_name = (PROPERTY_TYPES[prop["type"]]
                                     if prop["type"] < len(PROPERTY_TYPES)
                                     else "type%02X" % prop["type"])
                        print("    %-14s +0x%X #%08X" %
                              (type_name, prop["offset"], prop["name"]))
                found += 1
        except (ValueError, struct.error, sdconvert.ConvertError):
            continue
    if not found:
        raise SystemExit("resource #%08X not found in %s*.big (%s)" % (wanted, prefix, which))


def validate_conversion(section_name, layer_filter=""):
    needle = layer_filter.lower()
    seen = set()
    failed = 0
    for path, uid, layer_name, tw_data, sd_data in common_layers([section_name]):
        if uid in seen or (needle and needle not in layer_name.lower()):
            continue
        seen.add(uid)
        converted = sdconvert.scene_layer(sd_data)
        before = [(obj["name"], object_position(sd_data, obj)) for obj in layer_objects(sd_data)]
        after = [(obj["name"], object_position(converted, obj)) for obj in layer_objects(converted)]
        geo_diffs = [i for i in range(0xC0, 0x190) if converted[i] != tw_data[i]]
        expected_size = len(sd_data) - (qoffset(sd_data, 0x70) - 0x190)
        ok = before == after and len(converted) == expected_size
        failed += not ok
        diff_text = ("none" if not geo_diffs else
                     "%d, first %s" % (len(geo_diffs), ",".join("%X" % x for x in geo_diffs[:12])))
        print("%s %-40s len converted/TW %d/%d masks %08X/%08X/%08X geo diffs %s" %
              ("OK " if ok else "BAD", layer_name, len(converted), len(tw_data),
               struct.unpack_from("<I", sd_data, 0x118)[0],
               struct.unpack_from("<I", converted, 0x118)[0],
               struct.unpack_from("<I", tw_data, 0x118)[0], diff_text))
    if not seen:
        raise SystemExit("no matching layers")
    if failed:
        raise SystemExit("%d conversion(s) failed structural validation" % failed)


def missing_layers(pattern=""):
    tw, sd = world.Game(TW_DIR), world.Game(SD_DIR)
    sections = [record[2] for record in world.parse(tw.read(world.REGION))["sections"]]
    regex = re.compile(pattern, re.I) if pattern else None
    rows = []
    for section_name in sections:
        tw_layers = layers_in_section(tw, section_name)
        sd_layers = layers_in_section(sd, section_name)
        tw_uids = {uid for uid, _name in tw_layers}
        for (uid, name), (path, data) in sd_layers.items():
            if uid in tw_uids:
                continue
            bounds = struct.unpack_from("<6f", data, 0xA0)
            center = tuple((bounds[i] + bounds[i + 3]) * 0.5 for i in range(3))
            rows.append((section_name, uid, name, center, path))

    prefixes = collections.Counter()
    for _section, _uid, name, _center, _path in rows:
        prefix = name.split("_")[0] if "_" in name else name
        prefixes[prefix] += 1
    print("missing Sleeping Dogs layers in Triad Wars' %d sections: %d" %
          (len(sections), len(rows)))
    print("largest name prefixes:", ", ".join("%s=%d" % item for item in prefixes.most_common(25)))
    selected = [row for row in rows if not regex or regex.search(row[2]) or regex.search(row[0])]
    if regex:
        print("matching %r: %d" % (pattern, len(selected)))
    for section_name, uid, name, center, _path in selected:
        print("%-22s #%08X (%8.1f,%8.1f,%6.1f) %s" %
              (section_name, uid, center[0], center[1], center[2], name))


def list_layers(which, section_name, pattern=""):
    game = world.Game(TW_DIR if which.upper() == "TW" else SD_DIR)
    regex = re.compile(pattern, re.I) if pattern else None
    rows = []
    for (uid, name), (_path, data) in layers_in_section(game, section_name).items():
        if regex and not regex.search(name):
            continue
        bounds = struct.unpack_from("<6f", data, 0xA0)
        center = tuple((bounds[i] + bounds[i + 3]) * 0.5 for i in range(3))
        rows.append((name, uid, center, bounds))
    print("%s %s: %d layers%s" %
          (which.upper(), section_name, len(rows), " matching %r" % pattern if pattern else ""))
    for name, uid, center, bounds in sorted(rows):
        print("#%08X center=(%8.1f,%8.1f,%6.1f) xy=(%8.1f..%8.1f,%8.1f..%8.1f) %s" %
              (uid, center[0], center[1], center[2], bounds[0], bounds[3],
               bounds[1], bounds[4], name))


def find_layers(which, pattern):
    game = world.Game(TW_DIR if which.upper() == "TW" else SD_DIR)
    sections = [record[2] for record in world.parse(game.read(world.REGION))["sections"]]
    regex = re.compile(pattern, re.I)
    rows = []
    for section_name in sections:
        for (uid, name), (_path, data) in layers_in_section(game, section_name).items():
            if not regex.search(name):
                continue
            bounds = struct.unpack_from("<6f", data, 0xA0)
            center = tuple((bounds[i] + bounds[i + 3]) * 0.5 for i in range(3))
            rows.append((section_name, uid, name, center, bounds))
    print("%s: %d layers matching %r" % (which.upper(), len(rows), pattern))
    for section_name, uid, name, center, bounds in rows:
        print("%-22s #%08X center=(%8.1f,%8.1f,%6.1f) xy=(%8.1f..%8.1f,%8.1f..%8.1f) %s" %
              (section_name, uid, center[0], center[1], center[2],
               bounds[0], bounds[3], bounds[1], bounds[4], name))


def resource_inventory(buf):
    """Return {type uid: {resource uid: debug name}} for qResourceData chunks."""
    out = collections.defaultdict(dict)
    if not buf:
        return out
    for offset, type_uid, _chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        if type_uid == 0 or data_size < 0x58:
            continue
        start = offset + 16 + data_offset
        resource_uid = struct.unpack_from("<I", buf, start + 0x18)[0]
        name = buf[start + 0x34:start + 0x58].split(b"\0", 1)[0].decode("latin1", "replace")
        out[type_uid][resource_uid] = name
    return out


def compare_resources(section_name):
    tw, sd = world.Game(TW_DIR), world.Game(SD_DIR)
    for resolution in ("HD", "SD"):
        for path in world.section_files(section_name, resolution):
            tw_buf, sd_buf = tw.read(path), sd.read(path)
            if not tw_buf and not sd_buf:
                continue
            tw_inv, sd_inv = resource_inventory(tw_buf), resource_inventory(sd_buf)
            print("\n%s bytes TW=%s SD=%s" %
                  (path, len(tw_buf) if tw_buf else "-", len(sd_buf) if sd_buf else "-"))
            for type_uid in sorted(set(tw_inv) | set(sd_inv)):
                a, b = tw_inv[type_uid], sd_inv[type_uid]
                missing = set(b) - set(a)
                type_name = sdconvert.TYPE_NAMES.get(type_uid, "#%08X" % type_uid)
                examples = ", ".join(b[uid] or "#%08X" % uid for uid in sorted(missing)[:5])
                print("  %-22s TW=%4d SD=%4d common=%4d missing=%4d%s" %
                      (type_name, len(a), len(b), len(set(a) & set(b)), len(missing),
                       " e.g. " + examples if examples else ""))


def material_texture_refs(buf):
    """Return material texture references and iTexture descriptors from one perm file."""
    texture_uids = set()
    references = collections.defaultdict(set)
    for offset, type_uid, _chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        start = offset + 16 + data_offset
        if type_uid == 0xCDBFA090 and data_size >= 0x58:
            texture_uids.add(struct.unpack_from("<I", buf, start + 0x18)[0])
        if type_uid != 0xF5F8516F or data_size < 0x80:
            continue
        material_name = buf[start + 0x34:start + 0x58].split(b"\0", 1)[0].decode("latin1", "replace")
        # Material's BitFlags128 is 16-byte aligned, so it begins at +0x60 and
        # mNumParams follows it at +0x70; the 0x38-byte parameter table starts at +0x80.
        count = struct.unpack_from("<I", buf, start + 0x70)[0]
        if count > 1000 or 0x80 + count * 0x38 > data_size:
            raise ValueError("material %s has an invalid parameter table" % material_name)
        for index in range(count):
            param = start + 0x80 + index * 0x38
            resource_uid = struct.unpack_from("<I", buf, param + 0x28)[0]
            resource_type = struct.unpack_from("<I", buf, param + 0x30)[0]
            if resource_type == 0x8B43FABF:  # Illusion::Texture resource type
                references[resource_uid].add(material_name)
    return texture_uids, references


def compare_material_refs(section_name):
    games = (("TW", world.Game(TW_DIR)), ("SD", world.Game(SD_DIR)))
    if os.path.isdir(PACKAGE_DIR):
        games += (("PACKAGE", world.Game(PACKAGE_DIR)),)
    for label, game in games:
        for resolution in ("HD", "SD"):
            path = world.section_files(section_name, resolution)[0]
            buf = game.read(path)
            if not buf:
                continue
            textures, references = material_texture_refs(buf)
            missing = set(references) - textures
            print("%s %s: %d texture descriptors, %d referenced, %d not local" %
                  (label, resolution, len(textures), len(references), len(missing)))
            for uid in sorted(missing)[:30]:
                print("  #%08X <- %s" % (uid, ", ".join(sorted(references[uid])[:5])))


def layout_record(game, section_name):
    """Return (slot, flags, visibility slot) directly from SectionLayout."""
    buf = game.read(world.REGION)
    for data, type_uid, _chunk_size in world.chunks(buf):
        if type_uid != 0x3E50F7D5:
            continue
        count = struct.unpack_from("<I", buf, data + 0x58)[0]
        rel = struct.unpack_from("<q", buf, data + 0x60)[0]
        records = data + 0x60 + rel
        for slot in range(count):
            offset = records + slot * 0x30
            name = buf[offset + 0x10:offset + 0x30].split(b"\0", 1)[0].decode("latin1")
            if name == section_name:
                flags, visibility = struct.unpack_from("<HH", buf, offset + 4)
                return slot, flags, visibility
    return None


def scenery_group_slots(buf):
    slots = []
    if not buf:
        return slots
    for offset, type_uid, _chunk_size, data_size, data_offset in sdconvert.iter_chunks(buf):
        if type_uid != 0x7480E00B or data_size < 0xAC:
            continue
        slots.append(struct.unpack_from("<HH", buf, offset + 16 + data_offset + 0xA8))
    return slots


def inspect_layout(section_name):
    """Compare region slots with the SceneryGroup slots stored in source and built files."""
    games = (("TW", world.Game(TW_DIR)), ("SD", world.Game(SD_DIR)))
    if os.path.isdir(PACKAGE_DIR):
        games += (("PACKAGE", world.Game(PACKAGE_DIR)),)
    for label, game in games:
        record = layout_record(game, section_name)
        print("%s layout: %s" %
              (label, "missing" if record is None else "slot=%d flags=%04X visibility=%d" % record))
        if record is not None:
            parsed = world.parse(game.read(world.REGION))
            center = parsed.get("spaces", {}).get(section_name)
            if center:
                print("  center=(%.1f, %.1f, %.1f)" % center)
            visibility = parsed.get("vis", {}).get(section_name)
            if visibility:
                print("  high: " + ", ".join(visibility["high"]))
                print("  low_sd: " + ", ".join(visibility["low_sd"]))
                print("  low_hd: " + ", ".join(visibility["low_hd"]))
                zone_names = tuple(parsed.get("zones", [])[index]
                                   if index < len(parsed.get("zones", [])) else "?"
                                   for index in visibility["zones"])
                print("  zones=%s %s" % (visibility["zones"], zone_names))
        for resolution in ("HD", "SD"):
            for path in world.section_files(section_name, resolution):
                buf = game.read(path)
                if not buf:
                    print("  %-2s %-8s missing" % (resolution, os.path.basename(path)))
                    continue
                digest = hashlib.sha256(buf).hexdigest()[:12]
                slots = scenery_group_slots(buf)
                suffix = (" SceneryGroup " + ", ".join("%d/%d" % pair for pair in slots)
                          if slots else "")
                print("  %-2s %-20s %9d bytes sha256=%s%s" %
                      (resolution, os.path.basename(path), len(buf), digest, suffix))


def main():
    command = sys.argv[1] if len(sys.argv) > 1 else "inventory"
    if command == "inventory":
        inventory(int(sys.argv[2]) if len(sys.argv) > 2 else 100)
    elif command == "compare" and len(sys.argv) > 2:
        compare(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None)
    elif command == "section" and len(sys.argv) > 2:
        section(sys.argv[2])
    elif command == "objects" and len(sys.argv) > 3 and sys.argv[2].upper() in ("TW", "SD"):
        dump_game_objects(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else "")
    elif command == "objects" and len(sys.argv) > 2:
        dump_objects(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else "")
    elif command == "hash" and len(sys.argv) > 2:
        for name in sys.argv[2:]:
            print("%08X %08X %s" % (sym(name), sym(name, True), name))
    elif command == "resolve" and len(sys.argv) > 2:
        resolve_hashes(sys.argv[2:])
    elif command == "resource" and len(sys.argv) > 3:
        find_resource(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else "Global")
    elif command == "validate" and len(sys.argv) > 2:
        validate_conversion(sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else "")
    elif command == "missing":
        missing_layers(sys.argv[2] if len(sys.argv) > 2 else "")
    elif command == "list" and len(sys.argv) > 3:
        list_layers(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else "")
    elif command == "find" and len(sys.argv) > 3:
        find_layers(sys.argv[2], sys.argv[3])
    elif command == "resources" and len(sys.argv) > 2:
        compare_resources(sys.argv[2])
    elif command == "materialrefs" and len(sys.argv) > 2:
        compare_material_refs(sys.argv[2])
    elif command == "layout" and len(sys.argv) > 2:
        inspect_layout(sys.argv[2])
    else:
        raise SystemExit(__doc__)


if __name__ == "__main__":
    main()
