"""Pack Noto Sans SC into a memory-mapped 2-bit Han character atlas."""
from pathlib import Path
from PIL import Image, ImageFont
import hashlib
import sys

src = Path(sys.argv[1])
expected = "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"
if hashlib.sha256(src.read_bytes()).hexdigest() != expected:
    raise SystemExit("Expected the documented Noto Sans SC variable font")
font = ImageFont.truetype(str(src), 20, layout_engine=ImageFont.Layout.BASIC)
font.set_variation_by_axes([440])
missing = bytes(font.getmask(chr(0xfffe)))
data = bytearray(b"WCH1")
count = 0
for cp in range(0x4e00, 0xa000):
    ch = chr(cp)
    x,y,_,_ = font.getbbox(ch, anchor="ls")
    mask = font.getmask(ch, mode="L")
    raw = bytes(mask)
    tile = Image.new("L", (20,20), 0)
    if raw != missing:
        count += 1
        tile.paste(Image.frombytes("L", mask.size, raw), (x, 18+y))
    a = tile.tobytes()
    for i in range(0, 400, 4):
        levels = 0
        for v in a[i:i+4]:
            levels = (levels << 2) | ((v * 3 + 127)//255)
        data.append(levels)
dst = Path(__file__).resolve().parents[1]/"assets/fonts/wave-han.bin"
dst.parent.mkdir(parents=True, exist_ok=True)
dst.write_bytes(data)
print(count, "glyphs", len(data), "bytes")
