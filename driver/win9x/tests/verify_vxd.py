"""Validate the actual LE image using only Python's standard library."""
from pathlib import Path
import struct
import sys


def check(condition, message):
    if not condition:
        raise ValueError(message)


# VXDLDR GetObjType: mask, required bits, loader object type.
# Numeric format facts checked against the Microsoft Me DDK loader; see ABI.md.
# RESIDENT is SCODE/SDATA (5/6), not the locked LCODE/LDATA types (1/2).
OBJECT_TYPES = (
    (0xe754, 0x2044, 1), (0x16714, 0x2014, 0x11),
    (0xe774, 0x2060, 2), (0xe734, 0x2030, 0x12),
    (0xe754, 0x2004, 3), (0xe774, 0x2020, 4),
    (0xe714, 0x2204, 5), (0xe734, 0x2220, 6),
    (0xe754, 0x0044, 7), (0xe754, 0x0054, 0x13),
    (0xe704, 0x0004, -1), (0xe754, 0xa044, 8),
    (0xe714, 0xa014, 0x14), (0xe754, 0xa004, 9),
    (0xe754, 0x6044, 0x0b), (0xe774, 0x6060, 0x0c),
)


def object_type(flags):
    return next((kind for mask, bits, kind in OBJECT_TYPES if flags & mask == bits), None)


def verify_image(image):
    word = lambda p: struct.unpack_from('<H', image, p)[0]
    dword = lambda p: struct.unpack_from('<I', image, p)[0]
    check(image[:2] == b'MZ', 'missing MZ stub')
    le = dword(0x3c)
    check(image[le:le+4] == b'LE\0\0', 'not little-endian LE')
    check(word(le+8) == 2 and word(le+10) == 4, 'not a 386 Win386/VxD image')
    check(dword(le+0x10) == 0x38000, 'not a dynamic VxD')
    check(dword(le+0x18) == 0 and dword(le+0x20) == 0, 'unexpected EXE entry/stack')
    check(dword(le+0x74) == 0, 'unexpected import modules / CRT dependency')
    page_size, pages = dword(le+0x28), dword(le+0x14)
    check(page_size == 4096, 'unexpected page size')
    count, table = dword(le+0x44), le+dword(le+0x40)
    check(count == 2, 'expected only locked data and locked code objects')
    entry = le+dword(le+0x5c)
    check(image[entry:entry+2] == b'\x01\x03', 'expected one 32-bit export')
    ddb_object = word(entry+2)
    check(1 <= ddb_object <= count, 'invalid DDB object number')
    check(ddb_object == 1 and image[entry+4] == 1 and dword(entry+5) == 0,
          'ordinal 1 must export DDB at data offset zero')
    check(image[entry+9] == 0, 'unexpected additional exports')
    page_map, data_start = le+dword(le+0x48), dword(le+0x80)
    objects, page_owners = [], {}
    for i in range(count):
        size, base, flags, first, n_pages, _ = struct.unpack_from('<6I', image, table+24*i)
        check(size > 0 and n_pages == (size+4095)//4096, 'bad object size/page count')
        kind = object_type(flags)
        check(kind is not None, f'VXDLDR does not recognize object {i+1} flags {flags:08x}')
        if i+1 == ddb_object:
            check(kind not in (3, 4, 5, 6),
                  f'VXDLDR rejects DDB object type {kind} (PCODE/PDATA/SCODE/SDATA); '
                  'use locked LCODE/LDATA, without RESIDENT')
        check(kind in (1, 2), f'object {i+1} is not locked LCODE/LDATA (type {kind})')
        check(flags & 0x2061 == 0x2061, 'object is not readable/shared/preloaded/32-bit')
        check(not flags & 0x10, 'discardable object in runtime driver')
        content = bytearray()
        for p in range(first-1, first-1+n_pages):
            entry = image[page_map+4*p:page_map+4*p+4]
            check(len(entry) == 4 and entry[3] == 0, 'invalid/iterated page')
            physical = int.from_bytes(entry[:3], 'big')
            check(1 <= physical <= pages, 'invalid physical page number')
            start = data_start+(physical-1)*page_size
            need = min(page_size, size-len(content))
            check(start+need <= len(image), 'truncated object')
            content.extend(image[start:start+need])
            page_owners[p] = (i, (p-first+1)*page_size)
        objects.append((size, base, flags, bytes(content)))
    check(objects[0][2] == 0x2063 and objects[1][2] == 0x2065,
          'expected writable data and executable code, both locked')
    data, code = objects[0][3], objects[1][3]
    check(data[12:20] == b'PCIOPL3 ', 'bad DDB name')
    check(struct.unpack_from('<HH', data, 4) == (0x400, 0), 'bad DDB SDK/device ID')
    check(data[8:10] == b'\x00\x01', 'expected driver version 0.1')
    check(word(le+0xc0) == 0 and word(le+0xc2) == 0x400,
          'LE device ID / SDK differs from DDB')
    name = le+dword(le+0x58)
    check(image[name:name+10] == b'\x07PCIOPL3\0\0', 'wrong loader module name')
    check(struct.unpack_from('<I', data, 64)[0] == 80, 'wrong Win40 DDB size')
    check(data[28:60] == bytes(32), 'unexpected application APIs/service table')
    check(b'WaitCycles\0' in data and b'SBBase\0' in data, 'settings names not locked')

    fix_pages, fix_records = le+dword(le+0x68), le+dword(le+0x6c)
    fixups = []
    for page in range(pages):
        pos = fix_records+dword(fix_pages+page*4)
        end = fix_records+dword(fix_pages+(page+1)*4)
        while pos < end:
            kind, flags, source, target = struct.unpack_from('<BBhB', image, pos)
            # The small driver uses internal, non-additive 32-bit fixups.
            check(kind == 7 and flags in (0, 0x10), 'unexpected/imported relocation')
            target_offset = dword(pos+5) if flags & 0x10 else word(pos+5)
            check(1 <= target <= count and target_offset < objects[target-1][0], 'bad fixup target')
            source_object, page_offset = page_owners[page]
            source += page_offset
            check(0 <= source <= objects[source_object][0]-4, 'bad fixup source')
            fixups.append((source_object, source, target-1, target_offset))
            pos += 9 if flags & 0x10 else 7
        check(pos == end, 'malformed fixup records')
    check(any(src == 0 and offset == 24 and dst == 1 for src, offset, dst, _ in fixups),
          'DDB control pointer lacks a code relocation')
    check(fixups, 'no internal relocations')
    services = [0x18094, 0x33800e, 0x33803b, 0x33803e,
                0x10003, 0x1001f, 0x10020, 0x10096, 0x10116]
    for service in services:
        check(code.count(b'\xcd\x20'+struct.pack('<I', service)) == 1,
              f'missing/duplicate VxD call {service:08x}')
    return len(fixups)


def verify(path):
    fixups = verify_image(path.read_bytes())
    print(f'PASS: {path.name}: dynamic LE, Win95 DDB, locked LDATA/LCODE, '
          f'{fixups} internal fixups, 9 service stubs, no imported modules.')


if __name__ == '__main__':
    try:
        verify(Path(sys.argv[1] if len(sys.argv) > 1 else 'dist/PCIOPL3.VXD'))
    except (ValueError, IndexError, struct.error, OSError) as error:
        print(f'FAIL: {error}', file=sys.stderr)
        sys.exit(1)
