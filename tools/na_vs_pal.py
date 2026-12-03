# Same check as check_layout.py, reported by address band, so the regions where NA moved show up.
import re, struct, sys
from collections import defaultdict
dol = open(sys.argv[1], 'rb').read()
offs = struct.unpack('>18I', dol[0:72]); addrs = struct.unpack('>18I', dol[72:144]); sizes = struct.unpack('>18I', dol[144:216])
def word(a):
    for o, b, s in zip(offs, addrs, sizes):
        if b <= a < b + s and s: return struct.unpack('>I', dol[o + a - b:o + a - b + 4])[0]
def endish(w): return w is not None and (w == 0x4E800020 or (w >> 26) == 18 or w == 0x4E800420 or w == 0x4C000064)
band = defaultdict(lambda: [0, 0]); first_bad = last_bad = None
for line in open(sys.argv[2]):
    m = re.match(r'(\S+) = \.(\w+):0x([0-9A-F]+); // type:function size:0x([0-9A-F]+)', line)
    if not m: continue
    a, sz = int(m[3], 16), int(m[4], 16)
    good = endish(word(a + sz - 4))
    band[a >> 20][0 if good else 1] += 1
for k in sorted(band): print(hex(k << 20), "fits %d  misfits %d" % tuple(band[k]))
bad = []
for line in open(sys.argv[2]):
    m = re.match(r'(\S+) = \.(\w+):0x([0-9A-F]+); // type:function size:0x([0-9A-F]+)', line)
    if m and not endish(word(int(m[3],16)+int(m[4],16)-4)): bad.append((int(m[3],16), m[1]))
print("first misfit", hex(bad[0][0]), bad[0][1]); print("last misfit", hex(bad[-1][0]), bad[-1][1])
