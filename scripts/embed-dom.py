"""Escape the in-process DOM adapter for the freestanding script helper."""
from pathlib import Path
import json

js = Path(__file__).resolve().parents[1]/'js'
source=(js/'dom.js').read_text(encoding='utf8')
lines=['/* Generated with scripts/embed-dom.py. Edit dom.js. */']
lines.extend(json.dumps(s).replace('?',r'\?') for s in source.splitlines(keepends=True))
with (js/'dom.inc').open('w',encoding='utf8',newline='\n') as out:
    out.write('\n'.join(lines)+'\n')
