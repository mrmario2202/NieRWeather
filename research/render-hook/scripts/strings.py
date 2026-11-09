import sys, re
data = open(sys.argv[1], 'rb').read()
minlen = int(sys.argv[2]) if len(sys.argv) > 2 else 6
for m in re.finditer(rb'[\x20-\x7e]{%d,}' % minlen, data):
    print(hex(m.start()), m.group().decode('ascii'))
for m in re.finditer(rb'(?:[\x20-\x7e]\x00){%d,}' % minlen, data):
    print(hex(m.start()), 'W', m.group().decode('utf-16le'))
