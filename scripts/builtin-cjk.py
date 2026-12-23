# Build a monochrome fallback from the bundled OFL glyph masks.
from pathlib import Path
import struct, re

text = Path('gui/ui_type.inc').read_text()
def numbers(name):
    body = text.split(name+'[]', 1)[1].split('{', 1)[1].split('}', 1)[0]
    return [int(n) for n in re.findall(r'\d+', body)]

ids = numbers('ui_ids')
pixels = numbers('ui_han')
assert len(pixels) == len(ids)*512
with open('gui/cjk16.bin','wb') as dst:
    dst.write(struct.pack('<4sI', b'CJK1', len(ids)))
    for index,cp in enumerate(ids):
        dst.write(struct.pack('<I',cp))
        for y in range(16):
            row = 0
            for x in range(16):
                p = index*512+y*32+x
                a,b = pixels[p],pixels[p+16]
                coverage = (a>>4)+(a&15)+(b>>4)+(b&15)
                row = (row<<1) | (coverage>=20)
            dst.write(struct.pack('>H',row))
