"""fielddiff.py SEC1,SEC2,... TYPE1,TYPE2,... : compare the same resources (matched by name uid) in Triad Wars and
Sleeping Dogs for the given chunk types (hex) and list the 4-byte fields that differ - finds layout changes."""
import sys, struct, collections
sys.path.insert(0, r"X:\projects\TriadWars\tools\WorldTools")
import world as W, sdconvert as C
BS = chr(92)
TW = W.Game(r"X:\projects\TriadWars\beta"); SD = W.Game(r"X:\projects\TriadWars\sleeping-dogs")
secs = sys.argv[1].split(","); types = [int(t, 16) for t in sys.argv[2].split(",")]
pairs = collections.defaultdict(list)
for s in secs:
    for kind in ("STD", "LOD", "XXX"):
        for ext in ("perm",):
            p = BS.join(["Data","World","Game","Section","HD",s,s+kind+"."+ext+".bin"])
            a, b = TW.read(p), SD.read(p)
            if not a or not b: continue
            def idx(buf):
                m = {}
                for o, uid, cs, ds, doff in C.iter_chunks(buf):
                    d = o + 16 + doff
                    m.setdefault((uid, struct.unpack_from("<I", buf, d + 0x18)[0]), buf[d:d + ds])
                return m
            ia, ib = idx(a), idx(b)
            for k in set(ia) & set(ib):
                if k[0] in types: pairs[k[0]].append((ia[k], ib[k]))
for t in types:
    P = pairs[t]
    same = [(x, y) for x, y in P if len(x) == len(y)]
    diffsz = collections.Counter(len(x) - len(y) for x, y in P if len(x) != len(y))
    print("== %08X pairs %d, same size %d, identical %d, size deltas %s" % (t, len(P), len(same), sum(x == y for x, y in same), dict(diffsz.most_common(5))))
    cnt = collections.Counter()
    for x, y in same:
        for o in range(0, min(len(x), 0x400), 4):
            if x[o:o+4] != y[o:o+4]: cnt[o] += 1
    print("   differing 4-byte fields (offset: pairs):", ", ".join("%X:%d" % kv for kv in sorted(cnt.items())[:40]))
    if same:
        x, y = next(((x, y) for x, y in same if x != y), same[0])
        print("   example size %X, header TW/SD:" % len(x))
        for o in range(0x50, min(len(x), 0x120), 16):
            print("     %03X  %-48s | %s" % (o, x[o:o+16].hex(" "), y[o:o+16].hex(" ")))
