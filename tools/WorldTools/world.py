"""world.py <game dir> : dump the world SectionLayout + BSP of a UFG game install (Triad Wars or Sleeping Dogs DE)."""
import sys, os, struct, glob, collections, pickle
sys.path.insert(0, r"X:\projects\TriadWars\server\LocalServer\LocalServer\tools")
from symhash import sym
import qcmp
BS = chr(92)

class Game:
    def __init__(self, root):
        self.root = root
        self.bix = {os.path.basename(p)[:-4]: open(p, "rb").read() for p in glob.glob(os.path.join(root, "*.bix"))}

    def find(self, path):
        pat = struct.pack("<I", sym(path, True))
        for n, b in self.bix.items():
            i = b.find(pat)
            while i >= 0:
                if i % 4 == 0:
                    return n, struct.unpack_from("<6I", b, i)
                i = b.find(pat, i + 1)
        return None

    def entry(self, path):
        """bigpack.SourceEntry for a stored file, or None."""
        from bigpack import SourceEntry
        f = self.find(path)
        if not f:
            return None
        n, (uid, off4, load_off, csize, cextra, usize) = f
        return SourceEntry(uid, os.path.join(self.root, n + ".big"), off4, load_off, csize, cextra, usize, path)

    def read(self, path):
        f = self.find(path)
        if not f:
            return None
        n, (uid, off4, load_off, csize, cextra, usize) = f
        with open(os.path.join(self.root, n + ".big"), "rb") as fh:
            packed = csize and csize != usize
            fh.seek(off4 * 4 + ((load_off & 0xFFF) if packed else 0))
            raw = fh.read(max(csize, usize) + 0x100)
        if raw[:8] == qcmp.MAGIC:
            return qcmp.decompress(raw, 0)[0]
        return raw[:usize]

def chunks(buf):
    o = 0
    while o + 16 <= len(buf):
        uid, csize, dsize, doff = struct.unpack_from("<IIII", buf, o)
        yield o + 16 + doff, uid, csize
        o += 16 + csize

def parse(buf):
    Q = lambda a: struct.unpack_from("<q", buf, a)[0]
    U = lambda a: struct.unpack_from("<I", buf, a)[0]
    H = lambda a: struct.unpack_from("<H", buf, a)[0]
    ptr = lambda a: a + Q(a) if Q(a) else 0
    res = {}
    for d, uid, csize in chunks(buf):
        if uid == 0x3E50F7D5:
            n = U(d + 0x58); ps = ptr(d + 0x60)
            secs = []
            for i in range(n):
                o = ps + i * 48
                secs.append((i, H(o + 4), buf[o + 16:o + 48].split(b"\0")[0].decode("latin1")))
            res["sections"] = secs
            # UFG::SectionVis (0x60 bytes): which sections must be resident when standing in one,
            # and the two zones it needs. Indices are vis indices (Section +6), mapped back to names.
            # Alt-layer sections (Sleeping Dogs' "X__Night", "X__Ghost"...) share their base
            # section's vis entry, so the table is shorter than the count at +0x68 suggests.
            vis2name = {}
            for i in range(n):
                vis2name.setdefault(H(ps + i * 48 + 6), secs[i][2])
            pv = ptr(d + 0x70); vis = {}
            for v in range(max(vis2name) + 1):
                a = pv + v * 0x60
                def lst(cnt_off, ptr_off, a=a):
                    p = ptr(a + ptr_off)
                    return [vis2name.get(H(p + 2 * k), "?") for k in range(H(a + cnt_off) if cnt_off < 0x20 else U(a + cnt_off))] if p else []
                vis[vis2name.get(v, "?")] = {"high": lst(4, 8), "low_sd": lst(6, 0x10), "low_hd": lst(0x48, 0x50),
                                             "zones": (H(a + 0x34), H(a + 0x36))}
            res["vis"] = vis
            nl = U(d + 0x78); pl = ptr(d + 0x80)
            res["layers"] = [(buf[pl + i * 48 + 16:pl + i * 48 + 48].split(b"\0")[0].decode("latin1"), U(pl + i * 48 + 8)) for i in range(nl)]
        elif uid == 0x4F05B59A:
            ns = U(d + 0x78); ps = ptr(d + 0x80)
            res["aabb"] = struct.unpack_from("<6f", buf, d + 0x88)
            sp = {}
            for i in range(ns):
                a = ps + i * 0x50
                sp[buf[a + 0x24:a + 0x44].split(b"\0")[0].decode("latin1")] = struct.unpack_from("<3f", buf, a + 0x14)
            res["spaces"] = sp
        elif uid == 0x43FF83A9:
            # zone table: 0x40-byte records, name at +0x24 (loaded as Data\World\<w>\Zone\<res>\<n>\<n>.perm.bin)
            nz = U(d + 0x58); pz = ptr(d + 0x60)
            res["zones"] = [buf[pz + i * 0x40 + 0x24:pz + i * 0x40 + 0x40].split(b"\0")[0].decode("latin1") for i in range(nz)]
    return res

def section_files(sec, res):
    """The six files of one world section at one resolution (HD/SD)."""
    return [BS.join(["Data", "World", "Game", "Section", res, sec, sec + k + "." + e + ".bin"])
            for k in ("STD", "LOD", "XXX") for e in ("perm", "temp")]

def zone_files(zone, res):
    return [BS.join(["Data", "World", "Game", "Zone", res, zone, zone + "." + e + ".bin"]) for e in ("perm", "temp")]

REGION = BS.join(["Data", "World", "Game", "Region.perm.bin"])

if __name__ == "__main__":
    root = sys.argv[1]
    g = Game(root)
    for world in ("Game", "HK", "World"):
        path = BS.join(["Data", "World", world, "Region.perm.bin"])
        f = g.find(path)
        print(world, "->", f)
        if f:
            buf = g.read(path)
            print("  region size", len(buf))
            r = parse(buf)
            pickle.dump(r, open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "world_%s.pkl" % os.path.basename(root.rstrip("\\/"))), "wb"))
            secs = r.get("sections", [])
            print("  sections", len(secs), "flags", collections.Counter(s[1] for s in secs), "layers", r.get("layers"))
            print("  bsp aabb", r.get("aabb"))
            inter = [s for s in secs if not s[2].startswith("Cell_")]
            print("  non-cell sections (%d):" % len(inter))
            for s in inter:
                c = r.get("spaces", {}).get(s[2])
                print("     #%d flags %04x %-24s center %s" % (s[0], s[1], s[2], "(%.0f, %.0f, %.0f)" % c if c else "?"))
            break
