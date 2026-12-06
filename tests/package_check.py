"""Release verifier fixtures: valid package, accidental private file, tampering and traversal."""
import hashlib
import json
import pathlib
import subprocess
import tempfile
import zipfile

root = pathlib.Path(__file__).resolve().parents[1]
dll = (root / 'build' / 'NieRWeather.dll').read_bytes()
commit = subprocess.check_output(['git', '-C', str(root), 'rev-parse', 'HEAD'], text=True).strip()
manifest = dict(version='0.2.0', commit=commit, builtDllSha256=hashlib.sha256(dll).hexdigest().upper())
base = {'NieRWeather/NieRWeather.dll': dll, 'README.md': b'fixture', 'LICENSE': b'fixture',
        'THIRD-PARTY-NOTICES.md': b'fixture', 'MinHook-LICENSE.txt': b'fixture',
        'manifest.json': json.dumps(manifest).encode(),
        'docs/SETTINGS.md': b'fixture', 'docs/TROUBLESHOOTING.md': b'fixture',
        **{f'examples/{n}.ini': b'fixture' for n in ('RegionalWeather', 'Quiet', 'Performance', 'Frequent')}}
with tempfile.TemporaryDirectory(prefix='nier_package_check_') as tmp:
    def verify(entries, success):
        path = pathlib.Path(tmp) / 'fixture.zip'
        with zipfile.ZipFile(path, 'w', compression=zipfile.ZIP_DEFLATED) as z:
            for name, data in entries.items(): z.writestr(name, data)
        result = subprocess.run(['python', str(root / 'tools' / 'verify_package.py'), str(path)], capture_output=True, text=True)
        assert (result.returncode == 0) == success, result
    verify(base, True)
    verify({**base, 'NieRWeather/NieRWeather.ini': b'personal settings'}, False)
    verify({**base, 'NieRWeather/NieRWeather.dll': dll[:-1]+bytes([dll[-1]^1])}, False)
    verify({**base, '../outside.txt': b'no'}, False)
    verify({**base, 'docs/REGIONAL-WEATHER-DRAFT.md': b'unshipped'}, False)
    verify({**base, 'examples/Extra.ini': b'unexpected'}, False)
    verify({k: v for k, v in base.items() if k != 'docs/SETTINGS.md'}, False)
    verify({k: v for k, v in base.items() if k != 'examples/Quiet.ini'}, False)
print('PASS: valid x64 release, private-file rejection, DLL tamper detection and traversal rejection')
