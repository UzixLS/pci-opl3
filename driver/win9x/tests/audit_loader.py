"""Optional original-DDK audit, not required by build.bat/test.bat.

Usage: python tests/audit_loader.py path/to/me_db170 [image.vxd expected_error ...]
Input is the Microsoft Me DDK me_dbg.CAB member me_db170 (VXDLDR.VXD).
Only its object pre-scan is executed on the build host, with mocked allocation.
"""
from pathlib import Path
import hashlib
import os
import struct
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
build = root / 'build'
build.mkdir(exist_ok=True)
image = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(image).hexdigest() == 'e111b99b4908c2b24a27af7bc2cec34e155749499dc8eb081a30cc31fd94268c', 'unexpected DDK loader version'
u32 = lambda offset: struct.unpack_from('<I', image, offset)[0]
le = u32(0x3c)
table, page_map, data = le+u32(le+0x40), le+u32(le+0x48), u32(le+0x80)
files = []
for index, name in ((4, 'ddk-pnp.bin'), (6, 'ddk-data.bin')):
    size, _, _, first, pages, _ = struct.unpack_from('<6I', image, table+24*index)
    content = bytearray()
    for page in range(first-1, first-1+pages):
        physical = int.from_bytes(image[page_map+4*page:page_map+4*page+3], 'big')
        offset = data+(physical-1)*4096
        content.extend(image[offset:offset+4096])
    output = build / name
    output.write_bytes(content[:size])
    files.append(str(output))

watcom = Path(os.environ.get('WATCOM', r'C:\Dev\ow'))
env = dict(os.environ, WATCOM=str(watcom), INCLUDE=f'{watcom}/h;{watcom}/h/nt')
env['PATH'] = str(watcom/'binnt') + os.pathsep + env['PATH']
commands = [
    ['wasm', '-zq', '-3p', r'-fo=build\audit_loader_asm.obj', r'tests\audit_loader.asm'],
    ['wcc386', '-zq', '-bt=nt', '-3s', '-mf', '-w4', '-we', r'-fo=build\audit_loader.obj', r'tests\audit_loader.c'],
    ['wlink', 'option', 'quiet', 'system', 'nt', 'name', r'build\audit_loader.exe',
     'file', r'build\audit_loader.obj,build\audit_loader_asm.obj'],
]
for command in commands:
    command[0] = str(watcom / 'binnt' / (command[0] + '.exe'))
    subprocess.run(command, cwd=root, env=env, check=True)
cases = sys.argv[2:] or [str(root/'dist/PCIOPL3.VXD'), '0']
subprocess.run([str(build/'audit_loader.exe'), *files, *cases], cwd=root, env=env, check=True)
