"""Name a stripped DOL's SDK functions from another game whose names are known.

    python tools/kin_names.py build/extract/sys/main.dol --kin KIN.dol KIN_symbols.txt --out build/names.tsv

Two games built with the same Nintendo SDK contain the same library functions
at different addresses. A function is matched when its code is the same once
everything that depends on an address is masked out, and it is the only one
like it in both games. Matches then help their neighbours: the linker keeps the
functions of a library in order, so an ambiguous function between two matched
ones is settled by its place (only if sizes and code agree too).
KIN_symbols.txt is the decomp-toolkit format ("name = .text:0xADDR; // type:function size:0xN").
"""
import argparse, collections, os, re, struct, sys
sys.path.insert(0, os.getcwd())                     # run from the folder holding wiikit/
from wiikit.dol import Image
from wiikit.recomp.discover import symbolise

LINE = re.compile(r"^(\S+) = \.(?:text|init)\S*:0x([0-9A-Fa-f]+); // type:function size:0x([0-9A-Fa-f]+)")


def mask(w):
    """A code word without what the linker writes into it."""
    op = w >> 26
    if op == 18:                                   # b, bl
        return w & 0xFC000003
    if op in (14, 15, 24, 25) or 32 <= op < 56:    # addi, addis, ori, oris, loads, stores: immediate
        return w & 0xFFFF0000
    return w


def code(img, addr, size):
    for s in img.text_segments():
        if s.vaddr <= addr and addr + size <= s.vaddr + len(s.data):
            return struct.unpack_from(f">{size // 4}I", s.data, addr - s.vaddr)
    return ()


def key(words):
    # trailing padding (zeros, nops) is not code
    n = len(words)
    while n and words[n - 1] in (0, 0x60000000):
        n -= 1
    return tuple(mask(w) for w in words[:n])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dol")
    ap.add_argument("--kin", nargs=2, action="append", required=True)
    ap.add_argument("--min-size", type=lambda x: int(x, 0), default=0x10)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    img = Image(a.dol)
    units, _ = symbolise(img, log=lambda m: None)
    units = [(s, e) for s, e in units]
    print("units:", len(units), units[:2], units[-1:])
    # symbolise gives (start, end-or-size): tell which
    size_of = (lambda s, e: e - s) if units[-1][1] > units[-1][0] else (lambda s, e: e)
    mine = collections.defaultdict(list)
    keys = {}
    for s, e in units:
        k = key(code(img, s, size_of(s, e)))
        keys[s] = k
        mine[k].append(s)
    starts = sorted(keys)
    pos = {s: i for i, s in enumerate(starts)}
    names, source = {}, {}
    for dol, sym in a.kin:
        kin = Image(dol)
        fs = []
        for line in open(sym, encoding="utf-8"):
            m = LINE.match(line)
            if m:
                fs.append((int(m[2], 16), int(m[3], 16), m[1]))
        fs.sort()
        ks = [key(code(kin, ad, sz)) for ad, sz, _ in fs]
        count = collections.Counter(ks)
        found = {}
        for i, ((ad, sz, n), k) in enumerate(zip(fs, ks)):
            if sz >= a.min_size and k and count[k] == 1 and len(mine.get(k, ())) == 1:
                found[i] = mine[k][0]
        direct = len(found)
        # neighbours: step out from each match while code still agrees
        while True:
            new = {}
            for i, s in found.items():
                for d in (1, -1):
                    j, p = i + d, pos[s] + d
                    if 0 <= j < len(fs) and 0 <= p < len(starts) and j not in found and ks[j] and keys[starts[p]] == ks[j]:
                        new.setdefault(j, set()).add(starts[p])
            new = {j: next(iter(v)) for j, v in new.items() if len(v) == 1}
            used = set(found.values())
            new = {j: s for j, s in new.items() if s not in used}
            if not new:
                break
            found.update(new)
        print(f"{os.path.basename(dol)}: {direct} by code, {len(found) - direct} more by place, of {len(fs)}")
        for i, s in found.items():
            if s not in names and not fs[i][2].startswith("fn_"):
                names[s], source[s] = fs[i][2], os.path.basename(dol)
    c = collections.Counter(names.values())
    names = {s: n for s, n in names.items() if c[n] == 1}
    with open(a.out, "w", encoding="utf-8") as f:
        f.write("addr\tname\tsource\n")
        for s in sorted(names):
            f.write(f"{s:08X}\t{names[s]}\t{source[s]}\n")
    print(len(names), "names ->", a.out)
    hooks = [l.split("#")[0].strip() for l in open("wiikit/runtime/hooks.txt")]
    hooks = [h for h in hooks if h and not h.startswith("@")]
    have = set(names.values())
    print("hooks named:", sum(h in have for h in hooks), "of", len(hooks), "| missing:", [h for h in hooks if h not in have])


main()
