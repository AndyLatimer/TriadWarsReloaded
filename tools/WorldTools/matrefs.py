"""matrefs.py SEC1,SEC2,... : resources (StateBlocks, shaders, textures) that the Sleeping Dogs materials of these
sections reference and Triad Wars does not have (HD perm files)."""
import sys, struct, collections, os
sys.path.insert(0, r"X:\projects\TriadWars\tools\WorldTools")
import world as W, sdconvert as C
BS = chr(92)
TYPES = {0x4D04C7F2: "StateBlock", 0x8B43FABF: "iTexture", 0x8B5561A1: "iShader", 0x12C800F2: "AlphaState", 0x3BC715E0: "RasterState"}
def names(buf):
    out = {}
    for o, uid, cs, ds, doff in C.iter_chunks(buf):
        d = o + 16 + doff
        out[struct.unpack_from("<I", buf, d + 0x18)[0]] = buf[d+0x34:d+0x58].split(b"\0")[0].decode("latin1")
    return out
tw = W.Game(r"X:\projects\TriadWars\beta"); sd = W.Game(r"X:\projects\TriadWars\sleeping-dogs")
tw_sb = names(tw.read(BS.join(["Data","Global","StateBlocks.perm.bin"])))
sd_sb = names(sd.read(BS.join(["Data","Global","StateBlocks.perm.bin"])))
tw_sh = names(open(r"X:\projects\TriadWars\beta\Data\shaders\shaders.perm.bin", "rb").read())
sdsh_path = [p for p in (r"X:\projects\TriadWars\sleeping-dogs\Data\shaders\shaders.perm.bin", r"X:\projects\TriadWars\sleeping-dogs\data\shaders\shaders.perm.bin") if os.path.exists(p)]
sd_sh = names(open(sdsh_path[0], "rb").read()) if sdsh_path else names(sd.read(BS.join(["Data","Shaders","Shaders.perm.bin"])) or b"")
print("TW: %d stateblocks, %d shader-file resources; SD: %d stateblocks, %d shader-file resources" % (len(tw_sb), len(tw_sh), len(sd_sb), len(sd_sh)))
secs = sys.argv[1].split(",")
refs = collections.defaultdict(set); local = set()
for s in secs:
    for kind in ("STD", "LOD", "XXX"):
        buf = sd.read(BS.join(["Data","World","Game","Section","HD",s,s+kind+".perm.bin"]))
        if not buf: continue
        local |= set(names(buf))
        for o, uid, cs, ds, doff in C.iter_chunks(buf):
            if uid != 0xF5F8516F: continue
            d = o + 16 + doff
            for i in range(struct.unpack_from("<I", buf, d + 0x70)[0]):
                b = d + 0x80 + 0x38 * i
                ru, ty = struct.unpack_from("<I", buf, b + 0x28)[0], struct.unpack_from("<I", buf, b + 0x30)[0]
                if ru != 0xFFFFFFFF: refs[TYPES.get(ty, "%08X" % ty)].add(ru)
for t, us in sorted(refs.items()):
    if t == "StateBlock": have, sdhave = tw_sb, sd_sb
    elif t in ("iShader", "AlphaState", "RasterState"): have, sdhave = tw_sh, sd_sh
    else: have, sdhave = {}, {}
    miss = [u for u in us if u not in have and u not in local]
    print("%-12s %4d refs, in TW global %4d, in the sections %4d, missing %4d%s" % (t, len(us), sum(u in have for u in us), sum(u in local for u in us), len(miss),
          ("  e.g. " + ", ".join("%08X %s" % (u, sdhave.get(u, "?")) for u in miss[:4])) if miss else ""))
