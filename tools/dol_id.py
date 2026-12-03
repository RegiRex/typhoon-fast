"""Say which release of The Last Story a main.dol is, by its SHA-1.

    python tools/dol_id.py build/extract/sys/main.dol
"""
import hashlib
import sys

KNOWN = {
    "d4275869483fbc681f2ce6eddfbd9742e40c6b64": "Europe (SLSP01): the release the port and the decompilation were made on",
    "ed4f97b86dcca0634e9b6ff33e8648f2a779f1c5": "North America (disc ID SLSEXJ): same code addresses as Europe outside 804D0328-805BFAC0 (docs/na-vs-pal.md)",
}

h = hashlib.sha1(open(sys.argv[1], "rb").read()).hexdigest()
print(f"main.dol {h}: {KNOWN.get(h, 'unknown release: the port may not match it, see docs/na-vs-pal.md')}")
