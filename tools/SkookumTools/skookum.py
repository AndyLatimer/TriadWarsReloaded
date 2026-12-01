"""skookum.py - read Triad Wars' compiled SkookumScript (Data\\Scripts\\Classes.skoo-bin).

Names in the binary are qSymbol hashes (the same CRC-32 as the rest of the
engine, see server/LocalServer/LocalServer/tools/symhash.py). This tool rebuilds
a name dictionary from every identifier found in the game executables and in
the script binaries' own strings, then decodes class layouts and method
signatures.

usage (python 3, from any folder):
  skookum.py dict                    build skookum_names.pkl (a minute or two)
  skookum.py sig NAME [NAME...]      signatures of methods/coroutines called NAME
  skookum.py class NAME              data members of script class NAME
  skookum.py grep REGEX              recovered names matching REGEX
  skookum.py near NAME [BYTES]       names and strings around each use of NAME

Paths default to this repository's beta/ (Triad Wars) and sleeping-dogs/.

Binary layout notes (verified on FightClub, CL 541920):
  * header: u32 size, u32 0x1CDEC0CB, ..., then the class tree: u32 name,
    u32 flags, u16 subclass count, subclasses recursively (starts with Object).
  * class block: u32 name, u16 data member count, members of 9 bytes
    (u32 name, u8 type kind, u32 class), u16 class data count, u32 method count...
  * type descriptor: u8 kind (0 class, 1 metaclass, 2 typed list = class + item type,
    4 class union, ...) followed by its data.
  * invokable declaration: u8 invokable type (0 script method, 2 C++ method,
    3 C++ coroutine, 5 script coroutine), u32 name, u8 param count, per param
    u8 kind (0 = no default) + u32 name + type, u8 group param count,
    return type, then the code (script ones only). Params with defaults are
    not decoded.
"""
import os, re, struct, sys, pickle

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "WorldTools"))
sys.path.insert(0, os.path.join(ROOT, "server", "LocalServer", "LocalServer", "tools"))
from symhash import sym  # noqa: E402

DICT = os.path.join(HERE, "skookum_names.pkl")
SCRIPT = "\\".join(["Data", "Scripts", "Classes.skoo-bin"])


def load_script(game_dir):
    import world
    return world.Game(game_dir).read(SCRIPT)


def build_dict():
    tw = load_script(os.path.join(ROOT, "beta"))
    blobs = [tw, open(os.path.join(ROOT, "beta", "TriadWars.exe"), "rb").read()]
    sd_dir = os.path.join(ROOT, "sleeping-dogs")
    if os.path.isfile(os.path.join(sd_dir, "sdhdship.exe")):
        blobs += [load_script(sd_dir), open(os.path.join(sd_dir, "sdhdship.exe"), "rb").read()]
    vals = set(struct.unpack_from("<I", tw, i)[0] for i in range(len(tw) - 3))
    toks = set()
    for blob in blobs:
        for s in re.findall(rb"[A-Za-z_@][A-Za-z0-9_@\?!]{2,60}", blob):
            toks.add(s.decode())
    pre = ["", "@", "@@", "_", "set_", "get_", "is_", "_wait_until_", "_private_", "private_", "has_", "on_",
           "_process_", "_wait_for_", "enable_", "disable_", "add_", "remove_", "init_", "cleanup_", "start_", "stop_"]
    names = {}
    for t in toks:
        for cand in [p + t for p in pre] + [t + "?", t.lower()]:
            h = sym(cand)
            if h in vals and h not in names:
                names[h] = cand
    pickle.dump(names, open(DICT, "wb"))
    print("%d names recovered from %d tokens -> %s" % (len(names), len(toks), DICT))


class Script:
    def __init__(self):
        self.b = load_script(os.path.join(ROOT, "beta"))
        self.names = pickle.load(open(DICT, "rb"))

    def u32(self, o):
        return struct.unpack_from("<I", self.b, o)[0]

    def n(self, h):
        return self.names.get(h, "#%08x" % h)

    def tdesc(self, o):
        b = self.b
        k = b[o]
        if k in (0, 1):
            c = self.u32(o + 1)
            if c not in self.names:
                return None, o
            return ("<%s>" % self.names[c] if k == 1 else self.names[c]), o + 5
        if k == 2:
            c = self.u32(o + 1)
            item, o2 = self.tdesc(o + 5)
            if c not in self.names or item is None:
                return None, o
            return "%s{%s}" % (self.names[c], item), o2
        return None, o

    def sig_at(self, o):
        b = self.b
        p = o + 4
        cnt = b[p]; p += 1
        if cnt > 12:
            return None
        params = []
        for _ in range(cnt):
            kind = b[p]; p += 1
            if kind != 0:
                return None
            nm = self.u32(p); p += 4
            t, p = self.tdesc(p)
            if t is None:
                return None
            params.append("%s %s" % (t, self.n(nm)))
        g = b[p]; p += 1
        if g > 8:
            return None
        for _ in range(g):
            nm = self.u32(p); p += 4
            t, p = self.tdesc(p)
            if t is None:
                return None
            params.append("; %s %s" % (t, self.n(nm)))
        r, _ = self.tdesc(p)
        if r is None:
            return None
        return "(%s) %s" % (", ".join(params), r)

    def find(self, name):
        return [m.start() for m in re.finditer(re.escape(struct.pack("<I", sym(name))), self.b)]

    def sigs(self, name):
        kinds = {0: "method", 2: "C++ method", 3: "C++ coroutine", 5: "coroutine"}
        out = set()
        for o in self.find(name):
            s = self.sig_at(o)
            if s and self.b[o - 1] in kinds:
                out.add("%-13s %s%s" % (kinds[self.b[o - 1]], name, s))
        return sorted(out)

    def class_members(self, name):
        h = sym(name)
        for o in self.find(name):
            cnt = struct.unpack_from("<H", self.b, o + 4)[0]
            if not 0 < cnt < 200:
                continue
            p, rows, ok = o + 6, [], True
            for _ in range(cnt):
                nm, k, cl = struct.unpack_from("<IBI", self.b, p)
                if k == 0 and cl not in self.names:
                    ok = False
                    break
                # kind 0: class; other kinds carry an index (typed lists, unions...)
                rows.append("%-40s %s" % (self.n(nm), self.names[cl] if k == 0 else "kind %d #%d" % (k, cl)))
                p += 9
            if ok:
                return o, rows
        return None, []

    def near(self, name, span=400):
        for o in self.find(name):
            out, i = [], o - span
            while i < o + span:
                v = self.u32(i)
                if v in self.names and self.names[v] not in ("Object", "Object0"):
                    out.append(self.names[v]); i += 4; continue
                m = re.match(rb"[\x20-\x7e]{5,}", self.b[i:i + 120])
                if m:
                    out.append('"%s"' % m.group().decode()); i += len(m.group()); continue
                i += 1
            print("@%#x: %s" % (o, " ".join(out)))


def main():
    if len(sys.argv) < 2:
        print(__doc__); return
    cmd, args = sys.argv[1], sys.argv[2:]
    if cmd == "dict":
        build_dict(); return
    s = Script()
    if cmd == "sig":
        for a in args:
            r = s.sigs(a)
            print("\n".join(r) if r else "%s: no declaration decoded" % a)
    elif cmd == "class":
        o, rows = s.class_members(args[0])
        print("%s @%s: %d data members" % (args[0], hex(o) if o else "?", len(rows)))
        print("\n".join("  " + r for r in rows))
    elif cmd == "grep":
        for v in sorted(set(s.names.values())):
            if re.search(args[0], v):
                print(v)
    elif cmd == "near":
        s.near(args[0], int(args[1]) if len(args) > 1 else 400)
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
