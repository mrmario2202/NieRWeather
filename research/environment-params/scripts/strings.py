# Static string extractor (ASCII + UTF-16LE). Reads file as bytes only.
import sys, re
path = sys.argv[1]; minlen = int(sys.argv[2]) if len(sys.argv) > 2 else 5
data = open(path, 'rb').read()
out = sys.stdout
out.reconfigure(encoding='utf-8', errors='replace')
for m in re.finditer(rb'[\x20-\x7e]{%d,}' % minlen, data):
    out.write('A %08x %s\n' % (m.start(), m.group().decode('ascii')))
for m in re.finditer(rb'(?:[\x20-\x7e]\x00){%d,}' % minlen, data):
    out.write('W %08x %s\n' % (m.start(), m.group().decode('utf-16le')))
