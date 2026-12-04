"""Compares two runs of scenes (vulkan/test): for each picture, how many pixels differ.

    python3 compare.py DIR_A DIR_B

Reads the renderer's own PNGs (RGBA, unfiltered rows) with the standard library only.
"""
import os
import struct
import sys
import zlib


def read_png(path):
    data = open(path, 'rb').read()
    at, idat, w, h = 8, b'', 0, 0
    while at < len(data):
        n, kind = struct.unpack('>I4s', data[at:at + 8])
        body = data[at + 8:at + 8 + n]
        if kind == b'IHDR':
            w, h = struct.unpack('>II', body[:8])
        elif kind == b'IDAT':
            idat += body
        at += 12 + n
    raw = zlib.decompress(idat)
    stride = 4 * w
    rows = []
    for y in range(h):
        line = raw[y * (stride + 1):(y + 1) * (stride + 1)]
        if line[0] != 0:
            raise ValueError(f'{path}: filtered rows are not read here')
        rows.append(line[1:])
    return w, h, b''.join(rows)


def main(a, b):
    bad = 0
    for name in sorted(os.listdir(a)):
        if not name.endswith('.png') or not os.path.exists(os.path.join(b, name)):
            continue
        wa, ha, x = read_png(os.path.join(a, name))
        wb, hb, y = read_png(os.path.join(b, name))
        if (wa, ha) != (wb, hb):
            print(f'{name}: sizes differ'); bad += 1; continue
        n = worst = 0
        for i in range(0, len(x), 4):
            if name.endswith('_z.png'):              # 24-bit depth in red, green, blue
                d = abs((x[i] << 16 | x[i + 1] << 8 | x[i + 2]) - (y[i] << 16 | y[i + 1] << 8 | y[i + 2]))
            else:
                d = max(abs(x[i + k] - y[i + k]) for k in range(4))
            if d > 2:
                n += 1
            worst = max(worst, d)
        # Lines are drawn by slightly different rules (OpenGL's diamond exit, Vulkan's rectangles):
        # the line strip of 'primitives' may differ by a few pixels along its slanted edges.
        ok = n == 0 or (name.startswith('primitives_') and n <= 200)
        bad += not ok
        print(f'{name:36s} {"ok" if ok else "DIFFERS":8s} {n:7d} pixels differ by more than 2 (largest difference {worst})')
    print('all the same' if not bad else f'{bad} pictures differ')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1], sys.argv[2]))
