"""Package dist files with checksums."""
from pathlib import Path
import hashlib
import runpy
import zipfile
import zlib

root = Path(__file__).resolve().parent
dist = root / 'dist'
verify = runpy.run_path(str(root / 'tests' / 'verify_vxd.py'))['verify']
verify(dist / 'PCIOPL3.VXD')
names = ['PCIOPL3.VXD', 'PCIOPL3.INF', 'OPLTEST.EXE', 'PCISTAT.EXE',
         'PCILOAD.EXE', 'SBEMUL.REG', 'INSTALL.TXT']
payload = {name: (dist / name).read_bytes() for name in names}
lines = ['PCI-OPL3 0.1 for Windows 95/98/Me', '']
for name, data in payload.items():
    lines.append(f'{name}: {len(data)} bytes, CRC32 {zlib.crc32(data):08X}')
    lines.append(f'  SHA256 {hashlib.sha256(data).hexdigest()}')
payload['BUILD.TXT'] = ('\r\n'.join(lines) + '\r\n').encode('ascii')
(dist / 'BUILD.TXT').write_bytes(payload['BUILD.TXT'])
archive = dist / 'PCIOPL3.ZIP'
with zipfile.ZipFile(archive, 'w', zipfile.ZIP_DEFLATED) as output:
    for name in payload:
        output.write(dist / name, name)
with zipfile.ZipFile(archive) as output:
    assert output.testzip() is None
    assert {name: output.read(name) for name in output.namelist()} == payload
print(f'Created and verified {archive}')
