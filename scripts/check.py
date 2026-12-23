from pathlib import Path
frames = []
for name in ('home','clock'):
    raw = Path('build',name+'.ppm').read_bytes()
    magic, dims, limit, data = raw.split(b'\n',3)
    width,height = map(int,dims.split())
    assert magic == b'P6' and limit == b'255'
    assert len(data) == 3*width*height and len(set(data)) > 64
    frames.append(data)
assert frames[0] != frames[1]
print('Desktop and clock render checks passed')
