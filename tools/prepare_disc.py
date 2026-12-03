"""Take from a disc image only what the build and the game's start need (about 9 MB).

    python tools/prepare_disc.py GAME.wbfs OUT_DIR        (from upstream/pc-thelaststory)

The game reads everything else from the image itself while it runs
(wiikit/runtime/image.cpp), so the disc is never extracted.
OUT_DIR/partition.txt holds the disc's own key: local only, like the rest.
OUT_DIR/image.txt says where the image is: it has to stay there to play.
"""
import os
import sys

sys.path.insert(0, os.getcwd())
from wiikit import disc as D  # noqa: E402

image, out = sys.argv[1:3]
disc, p = D.open_partition(image)
b = p.boot()
disc.seek(0x4E000)
region = disc.read(0x20)
app = p.read(0x2440, 0x20)
files = {"sys/boot.bin": b["raw"], "sys/bi2.bin": p.read(0x440, 0x2000), "sys/fst.bin": p.read(b["fst"], b["fst_size"]),
         "sys/main.dol": p.read(b["dol"], p.dol_size(b["dol"])),
         "sys/apploader.img": p.read(0x2440, 0x20 + D.be32(app, 0x14) + D.be32(app, 0x18)),
         "disc/region.bin": region, "ticket.bin": p.ticket, "tmd.bin": p.tmd,
         "partition.txt": f"{p.base + p.data_off:x}\n{p.title_key.hex()}\n".encode(),
         "image.txt": os.path.abspath(image).encode() + b"\n"}
for rel, off, size in p.files():
    if rel == "LastWorld.sel":                         # names for the recompiler (tools/names.py)
        files["files/" + rel] = p.read(off, size)
for rel, data in files.items():
    dst = os.path.join(out, *rel.split("/"))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, "wb").write(data)
print(f"{len(files)} files, {sum(map(len, files.values())) / 1e6:.1f} MB -> {out}")
