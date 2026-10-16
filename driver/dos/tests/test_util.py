"""Build util.inc alone and exercise its parsing contracts in Unicorn.

Run: python tests/test_util.py
Requires Open Watcom (WATCOM or C:\\Dev\\ow) and Unicorn, as test_driver.py does.
"""
import os
from pathlib import Path
import struct
import subprocess
import sys
import unittest

DOS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(DOS / ".test-deps"))
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16
from unicorn.x86_const import (
    UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX,
    UC_X86_REG_SI, UC_X86_REG_DI, UC_X86_REG_BP, UC_X86_REG_SP,
    UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS,
    UC_X86_REG_IP, UC_X86_REG_EFLAGS,
)


class UtilTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build = DOS / "tests" / "__pycache__"
        build.mkdir(exist_ok=True)
        watcom = Path(os.environ.get("WATCOM", r"C:\Dev\ow")) / "binnt"
        obj, com = build / "util_callers.obj", build / "util_callers.com"
        subprocess.run([str(watcom / "wasm.exe"), "-zq", "-0", f"-fo={obj}",
                        str(DOS / "tests" / "util_callers.asm")], cwd=DOS, check=True)
        subprocess.run([str(watcom / "wlink.exe"), "option", "quiet", "format",
                        "dos", "com", "name", str(com), "file", str(obj)],
                       cwd=DOS, check=True)
        cls.image = com.read_bytes()
        cls.entries = dict(zip(("spaces", "decimal", "hex"),
                               struct.unpack_from("<HHH", cls.image)))

    def invoke(self, routine, data, length=None):
        length = len(data) if length is None else length
        self.assertLessEqual(length, len(data))
        uc = Uc(UC_ARCH_X86, UC_MODE_16)
        uc.mem_map(0x10000, 0x10000)  # code
        uc.mem_map(0x30000, 0x1000)   # input, immediately before an unmapped page
        uc.mem_map(0x70000, 0x10000)  # stack
        uc.mem_write(0x10100, self.image)
        start = 0x1000 - len(data)
        if data:
            uc.mem_write(0x30000 + start, data)
        initial = {
            UC_X86_REG_AX: 0xA123, UC_X86_REG_BX: 0xB456,
            UC_X86_REG_CX: length, UC_X86_REG_DX: 0xD789,
            UC_X86_REG_SI: start, UC_X86_REG_DI: 0xDABC,
            UC_X86_REG_BP: 0xBDEF, UC_X86_REG_SP: 0xFFFC,
            UC_X86_REG_CS: 0x1000, UC_X86_REG_DS: 0x3000,
            UC_X86_REG_ES: 0x4000, UC_X86_REG_SS: 0x7000,
            UC_X86_REG_EFLAGS: 0x603,  # CF and DF initially set
        }
        for reg, value in initial.items():
            uc.reg_write(reg, value)
        uc.mem_write(0x7FFFC, struct.pack("<H", 0x80))
        uc.emu_start(0x10000 + self.entries[routine], 0x10080, count=20000)
        self.assertEqual(uc.reg_read(UC_X86_REG_IP), 0x80)
        self.assertEqual(uc.reg_read(UC_X86_REG_SP), 0xFFFE)
        preserved = [UC_X86_REG_BX, UC_X86_REG_DX, UC_X86_REG_BP,
                     UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS]
        if routine == "spaces":
            preserved += [UC_X86_REG_AX, UC_X86_REG_DI]
        for reg in preserved:
            self.assertEqual(uc.reg_read(reg), initial[reg], f"register {reg}")
        if data:
            self.assertEqual(bytes(uc.mem_read(0x30000 + start, len(data))), data)
        consumed = uc.reg_read(UC_X86_REG_SI) - start
        self.assertEqual(uc.reg_read(UC_X86_REG_CX), length - consumed)
        if routine != "spaces":
            self.assertEqual(uc.reg_read(UC_X86_REG_DI), consumed)
        return uc.reg_read(UC_X86_REG_AX), consumed, bool(uc.reg_read(UC_X86_REG_EFLAGS) & 1)

    def test_spaces_and_buffer_bounds(self):
        for data, length, consumed in ((b"", 0, 0), (b" ", 0, 0),
                                       (b"   X", 4, 3), (b"   X", 2, 2),
                                       (b" \tX", 3, 1), (b" " * 300, 300, 300)):
            with self.subTest(data=data, length=length):
                self.assertEqual(self.invoke("spaces", data, length)[1], consumed)

    def test_decimal_prefixes(self):
        for data, length, value, consumed in (
                (b"0", 1, 0, 1), (b"256", 3, 256, 3),
                (b"65535", 5, 65535, 5), (b"12345", 3, 123, 3),
                (b"12/next", 7, 12, 2), (b"42 ", 3, 42, 2),
                (b"0" * 300 + b"255", 303, 255, 303)):
            with self.subTest(data=data, length=length):
                self.assertEqual(self.invoke("decimal", data, length), (value, consumed, False))

    def test_hex_prefixes(self):
        for data, length, value, consumed in (
                (b"0", 1, 0, 1), (b"fFfF", 4, 65535, 4),
                (b"aBcD", 4, 0xABCD, 4), (b"1234", 2, 0x12, 2),
                (b"10h", 3, 16, 2), (b"0x10", 4, 0, 1),
                (b"0" * 300 + b"fF", 302, 255, 302)):
            with self.subTest(data=data, length=length):
                self.assertEqual(self.invoke("hex", data, length), (value, consumed, False))

    def test_no_digits(self):
        for routine in ("decimal", "hex"):
            for data, length in ((b"", 0), (b"1", 0), (b" ", 1),
                                 (b"+1", 2), (b"-1", 2), (b"g", 1), (b"\xff", 1)):
                with self.subTest(routine=routine, data=data, length=length):
                    self.assertEqual(self.invoke(routine, data, length), (0, 0, True))

    def test_overflow_preserves_valid_prefix(self):
        for routine, data, value, consumed in (
                ("decimal", b"65536", 6553, 4), ("decimal", b"65540", 6554, 4),
                ("decimal", b"99999", 9999, 4), ("decimal", b"655350", 65535, 5),
                ("hex", b"10000", 0x1000, 4), ("hex", b"fffff", 65535, 4),
                ("hex", b"00010000", 0x1000, 7)):
            with self.subTest(routine=routine, data=data):
                self.assertEqual(self.invoke(routine, data), (value, consumed, True))


if __name__ == "__main__":
    unittest.main(verbosity=2)
