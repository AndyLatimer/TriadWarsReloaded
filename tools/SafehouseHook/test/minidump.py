# minidump.py DUMP : exception, registers and return-address candidates of a crash_reports*.dmp (no symbols needed)
import struct, sys
b = open(sys.argv[1], "rb").read()
sig, ver, nstreams, rva = struct.unpack_from("<4sIII", b, 0)
streams = {}
for i in range(nstreams):
    t, size, r = struct.unpack_from("<III", b, rva + 12 * i)
    streams.setdefault(t, []).append((size, r))
def mstr(r):
    n = struct.unpack_from("<I", b, r)[0]; return b[r + 4:r + 4 + n].decode("utf-16le")
mods = []
size, r = streams[4][0]
n = struct.unpack_from("<I", b, r)[0]
for i in range(n):
    o = r + 4 + 108 * i
    base, sz = struct.unpack_from("<QI", b, o)
    name = mstr(struct.unpack_from("<I", b, o + 20)[0])
    mods.append((base, sz, name.split("\\")[-1]))
def where(a):
    for base, sz, name in mods:
        if base <= a < base + sz: return "%s+0x%X" % (name, a - base)
    return "?"
size, r = streams[6][0]
tid = struct.unpack_from("<I", b, r)[0]
code, flags, rec, addr, npar = struct.unpack_from("<IIQQI", b, r + 8)
pars = struct.unpack_from("<15Q", b, r + 8 + 32)[:npar]
csize, crva = struct.unpack_from("<II", b, r + 8 + 152)
print("thread %d exception 0x%08X at 0x%X (%s) params %s" % (tid, code, addr, where(addr), [hex(p) for p in pars]))
ctx = b[crva:crva + csize]
regs = ["rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi","r8","r9","r10","r11","r12","r13","r14","r15","rip"]
vals = struct.unpack_from("<17Q", ctx, 0x78)
R = dict(zip(regs, vals))
print(" ".join("%s=%X" % (k, v) for k, v in R.items()))
# stack of that thread
size, r = streams[3][0]
n = struct.unpack_from("<I", b, r)[0]
for i in range(n):
    o = r + 4 + 48 * i
    t = struct.unpack_from("<I", b, o)[0]
    if t != tid: continue
    start, msize, mrva = struct.unpack_from("<QII", b, o + 24)
    stack = b[mrva:mrva + msize]
    rsp = R["rsp"]
    print("stack candidates (return addresses in modules):")
    k = 0
    for off in range(max(0, rsp - start), len(stack) - 8, 8):
        v = struct.unpack_from("<Q", stack, off)[0]
        w = where(v)
        if w != "?" and not w.startswith(("ntdll", "KERNEL")) or (w.startswith("ntdll") and k < 3):
            print("  [rsp+%04X] %X %s" % (start + off - rsp, v, w)); k += 1
            if k > 40: break
