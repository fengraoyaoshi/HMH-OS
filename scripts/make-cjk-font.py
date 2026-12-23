"""Build cjk16.bin for the HMH OS GUI from GNU Unifont's BDF.

The GUI keeps its own 8x16 ASCII font (Noto Sans SC) and loads this file
at startup for everything else. Format (little endian):

    magic  "CJK1"
    u32    count
    count * { u32 codepoint; u8 bitmap[32]; }   /* sorted by codepoint */

Bitmap layout: 16 rows of 16 pixels, 2 bytes per row, most significant bit
leftmost (that is exactly how Unifont stores it).
"""
import gzip
import struct
import sys
import tarfile

TAR = sys.argv[1]
BDF = "unifont-16.0.04/font/precompiled/unifont-16.0.04.bdf.gz"
OUT = "gui/cjk16.bin"

RANGES = [
    (0x00A0, 0x00FF),   # latin-1 supplement
    (0x2000, 0x206F),   # general punctuation
    (0x2500, 0x257F),   # box drawing
    (0x3000, 0x303F),   # CJK punctuation
    (0x4E00, 0x9FFF),   # CJK unified ideographs
    (0xFF00, 0xFFEF),   # half/full width forms
]


def wanted(cp):
    for lo, hi in RANGES:
        if lo <= cp <= hi:
            return True
    return False


def parse_bdf(data):
    glyphs = {}
    cur = None
    in_bitmap = False
    rows = []
    for line in data.splitlines():
        line = line.strip()
        if line.startswith("ENCODING"):
            cur = int(line.split()[1])
            rows = []
        elif line == "BITMAP":
            in_bitmap = True
        elif line == "ENDCHAR":
            if cur is not None and wanted(cur) and rows:
                bits = bytearray()
                for r in rows[:16]:
                    v = int(r, 16) if r else 0
                    bits += struct.pack(">H", v & 0xFFFF)
                while len(bits) < 32:
                    bits += b"\x00\x00"
                glyphs[cur] = bytes(bits[:32])
            in_bitmap = False
            cur = None
        elif in_bitmap:
            rows.append(line)
    return glyphs


def main():
    with tarfile.open(TAR, "r:gz") as t:
        m = t.getmember(BDF)
        raw = gzip.decompress(t.extractfile(m).read())
    glyphs = parse_bdf(raw.decode("latin-1"))
    print("glyphs found:", len(glyphs))

    keys = sorted(glyphs)
    with open(OUT, "wb") as f:
        f.write(b"CJK1")
        f.write(struct.pack("<I", len(keys)))
        for cp in keys:
            f.write(struct.pack("<I", cp))
            f.write(glyphs[cp])

    import os
    print("wrote", OUT, os.path.getsize(OUT), "bytes")
    # sanity
    for probe in (0x4E00, 0x4E2D, 0x6587, 0x8BBE, 0x7F6E):
        print("U+%04X present: %s" % (probe, probe in glyphs))


if __name__ == "__main__":
    main()
