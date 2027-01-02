"Check the public image payload independently of the host filesystem."
import gzip
import sys
from pathlib import Path

def unpack(raw):
    pos = 0
    entries = {}
    while True:
        h = raw[pos:pos + 110]
        if len(h) != 110 or h[:6] != b'070701':
            raise ValueError('invalid newc header')
        size = int(h[54:62], 16)
        length = int(h[94:102], 16)
        pos += 110
        name = raw[pos:pos + length - 1].decode().removeprefix('./')
        pos = (pos + length + 3) & ~3
        if name == 'TRAILER!!!':
            if any(raw[pos:]):
                raise ValueError('unexpected appended data')
            return entries
        if name in entries or pos + size > len(raw):
            raise ValueError(f'duplicate or incomplete entry: {name}')
        entries[name] = raw[pos:pos + size]
        pos = (pos + size + 3) & ~3

files = unpack(gzip.decompress(Path(sys.argv[1]).read_bytes()))
expected = {'bin/busybox', 'bin/hmh-gui', 'bin/sh', 'etc/inittab', 'init'}
expected.update({'bin/apk.static', 'bin/hmh-xinput', 'bin/storage', 'bin/linux-session'})
keys = list(Path('assets/alpine-keys').glob('*.rsa.pub'))
if not keys or any(files.get('etc/apk/keys/' + p.name) != p.read_bytes() for p in keys):
    raise SystemExit('Alpine trust keys do not match release inputs')
expected.update('etc/apk/keys/' + p.name for p in keys)
expected.update({'bin/hmh-fetch', 'bin/network', 'bin/lease', 'etc/ssl/certs/ca-certificates.crt'})
if files.get('bin/hmh-fetch', b'')[:6] != b'\x7fELF\x02\x01' or files['bin/hmh-fetch'][18:20] != b'\x3e\0':
    raise SystemExit('Expected Linux x86-64 download worker')
if b'-----BEGIN CERTIFICATE-----' not in files.get('etc/ssl/certs/ca-certificates.crt', b''):
    raise SystemExit('Missing HTTPS trust roots')
expected.update('usr/share/hmh/' + item for item in (
    'LICENSE', 'NOTICE', 'OFL.txt', 'cjk16.bin', 'fonts/OFL-Arabic.txt',
    'fonts/han.bin', 'manual.txt', 'readme.txt'))
actual = {name for name, content in files.items() if content}
if actual != expected:
    raise SystemExit(f'Unexpected or missing live files: {actual ^ expected}')
gui = files['bin/hmh-gui']
if not gui.startswith(b'\x7fELF') or any(marker in gui for marker in (
        b'wave:home', b'wave:deck', b'hmh-stream', b'hmh-js', b'hmh.wave=', b'/usr/share/hmh/wave')):
    raise SystemExit('Expected the standalone desktop without Wave')
print(f'Live check passed, {len(actual)} payload files, no bundled browser')
