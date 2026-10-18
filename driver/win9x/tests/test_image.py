"""Regressions for loader rejection of an otherwise well-formed LE image."""
from pathlib import Path
import struct
from verify_vxd import object_type, verify_image

image = (Path(__file__).resolve().parents[1] / 'dist' / 'PCIOPL3.VXD').read_bytes()
le = struct.unpack_from('<I', image, 0x3c)[0]
objects = le + struct.unpack_from('<I', image, le+0x40)[0]
verify_image(image)

assert object_type(0x2263) == 6  # SDATA: rejected by PreScanObjects for a DDB
assert object_type(0x2265) == 5  # SCODE: static code
assert object_type(0x2063) == 2  # LDATA: locked data
assert object_type(0x2065) == 1  # LCODE: locked code

for flags in (0x2263, 0x2223, 0x2023, 0x2205, 0x2005):
    bad = bytearray(image)
    struct.pack_into('<I', bad, objects+8, flags)
    try:
        verify_image(bad)
    except ValueError as error:
        assert 'VXDLDR rejects DDB object type' in str(error), str(error)
    else:
        raise AssertionError(f'accepted invalid DDB flags {flags:x}')

bad = bytearray(image)
struct.pack_into('<I', bad, objects+24+8, 0x2265)
try:
    verify_image(bad)
except ValueError as error:
    assert 'not locked LCODE/LDATA' in str(error)
else:
    raise AssertionError('accepted static SCODE runtime object')

print('PASS: loader regressions: static and pageable DDBs rejected.')
