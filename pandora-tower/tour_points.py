"""Where the shader tour (PANDORA_TOUR, pandora.cpp) sends the hero: the places of
enemies and objects in every area, from the disc's own tables.

    python tour_points.py GAME.wbfs OUT.txt          (from a folder with wiikit in it)
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.getcwd())
from wiikit import disc as D  # noqa: E402

AREAS = "tra trb fia fib eaa eab waa wab mea meb lad sol hom hmf0 hmf1 hmf2 hkh0 hkh1 hkh2 hkr0 hkr1 hkr2 hku0 hku1 hku2".split()
APART = 15.0                                        # metres between two stops

_, part = D.open_partition(sys.argv[1])
stops = {a: [] for a in AREAS}
for rel, off, size in part.files():
    m = re.fullmatch(r"field/(\w+)/place_data_(enemy|gimmick)\.atb", rel)
    if not m or m[1] not in stops:
        continue
    b = part.read(off, size)
    rows, data, row = struct.unpack_from(">H", b, 6)[0], *struct.unpack_from(">HH", b, 0xA)
    t = re.search(rb"(..)\x40\x0c\x05\x00trans\x00", b[:data], re.S)
    if not t:
        continue
    at = struct.unpack(">H", t[1])[0]
    for i in range(rows):
        p = struct.unpack_from(">3f", b, data + i * row + at)
        if any(abs(v) > 1e5 or v != v for v in p):
            continue
        if all(sum((x - y) ** 2 for x, y in zip(p, q)) > APART ** 2 for q in stops[m[1]]):
            stops[m[1]].append(p)
with open(sys.argv[2], "w") as f:
    for i, a in enumerate(AREAS, 1):
        f.write("%d\n" % i)                        # its entrance
        for p in stops[a]:
            f.write("%d %.2f %.2f %.2f\n" % (i, *p))
print(sum(map(len, stops.values())), "stops:", {a: len(v) for a, v in stops.items()})
