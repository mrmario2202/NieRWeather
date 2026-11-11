"""Fingerprint production source, tests and build/check tools; excludes personal data and generated outputs."""
import hashlib
from pathlib import Path
root = Path(__file__).resolve().parents[1]
files = {root / 'build.ps1'}
files.update(p for p in (root/'src').rglob('*') if p.is_file() and p.suffix.lower() in {'.cpp','.c','.h','.inc'})
for folder in ('tools', 'tests'):
    files.update(p for p in (root/folder).iterdir() if p.is_file() and p.suffix.lower() in {'.py','.ps1','.cpp','.h'})
h = hashlib.sha256()
for path in sorted(files, key=lambda p: p.relative_to(root).as_posix()):
    h.update(path.relative_to(root).as_posix().encode()); h.update(b'\0')
    h.update(path.read_bytes()); h.update(b'\0')
print(h.hexdigest().upper())
