"""Verify the release ZIP's exact contents and DLL provenance; never extracts it."""
import argparse
import hashlib
import json
import pathlib
import re
import stat
import struct
import subprocess
import zipfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('archive', type=pathlib.Path)
p.add_argument('--dll', type=pathlib.Path)
a = p.parse_args()
allowed = {'NieRWeather/NieRWeather.dll', 'README.md', 'LICENSE', 'THIRD-PARTY-NOTICES.md', 'MinHook-LICENSE.txt', 'manifest.json',
           'docs/SETTINGS.md', 'docs/TROUBLESHOOTING.md', 'examples/Frequent.ini', 'examples/Performance.ini',
           'examples/Quiet.ini', 'examples/RegionalWeather.ini'}
with zipfile.ZipFile(a.archive) as z:
    for entry in z.infolist():
        name = entry.filename.replace('\\', '/')
        if stat.S_ISLNK(entry.external_attr >> 16) or (name.endswith('/') and name not in ('NieRWeather/', 'docs/', 'examples/')):
            raise SystemExit(f'Unexpected directory/link entry: {name}')
    files = [i for i in z.infolist() if not i.filename.replace('\\', '/').endswith('/')]
    names = [i.filename.replace('\\', '/') for i in files]
    entries = dict(zip(names, files))
    if len(names) != len(set(names)) or set(names) != allowed:
        raise SystemExit(f'Unexpected/missing/duplicate package entries: {names}')
    if any(i.file_size > 20 * 1024 * 1024 for i in files):
        raise SystemExit('Unexpectedly large package entry')
    manifest = json.loads(z.read(entries['manifest.json']).decode('utf-8-sig'))
    if not re.fullmatch(r'\d+\.\d+\.\d+', manifest['version']):
        raise SystemExit('Invalid package version')
    commit = manifest['commit']
    if not re.fullmatch(r'[0-9a-f]{40}', commit):
        raise SystemExit('Invalid source commit')
    root = pathlib.Path(__file__).resolve().parents[1]
    if subprocess.run(['git', '-C', str(root), 'cat-file', '-e', commit+'^{commit}'], capture_output=True).returncode:
        raise SystemExit('Manifest source commit is not in this checkout')
    packed = z.read(entries['NieRWeather/NieRWeather.dll'])
    if len(packed) < 64 or packed[:2] != b'MZ':
        raise SystemExit('Packaged plugin is not a Windows PE image')
    pe = struct.unpack_from('<I', packed, 0x3c)[0]
    if (pe + 26 > len(packed) or packed[pe:pe+4] != b'PE\0\0' or
        struct.unpack_from('<H', packed, pe+4)[0] != 0x8664 or
        not struct.unpack_from('<H', packed, pe+22)[0] & 0x2000 or
        struct.unpack_from('<H', packed, pe+24)[0] != 0x20b):
        raise SystemExit('Packaged plugin is not an x64 Windows DLL')
    dll_hash = hashlib.sha256(packed).hexdigest().upper()
    if dll_hash != manifest['builtDllSha256'].upper():
        raise SystemExit('DLL hash does not match manifest')
    if a.dll and hashlib.sha256(a.dll.read_bytes()).hexdigest().upper() != dll_hash:
        raise SystemExit('Packaged DLL differs from the validated local build')
print(json.dumps(dict(verified=True, version=manifest['version'], commit=commit,
                      dll_sha256=dll_hash, entries=sorted(names),
                      zip_sha256=hashlib.sha256(a.archive.read_bytes()).hexdigest().upper())))
