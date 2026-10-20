"""Execute the built COM in Unicorn with a modeled DOS/PCI BIOS and VIA latch.

This tests software control flow and actual assembled instructions, not VIA
electrical behavior, NMI timing, or a BIOS/DOS extender's interrupt routing.
Run after build.bat: python tests/test_driver.py
Dependency: unicorn 2.x (also found in dos/.test-deps for local development).
"""
import struct
import sys
import unittest
from pathlib import Path

DOS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(DOS / ".test-deps"))
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_INTR, UC_HOOK_INSN, UC_HOOK_CODE
from unicorn.x86_const import *

CH365, AUDIO, BRIDGE = 0x10, 0x85, 0x80
BASE, LATCH = 0xC000, 0xD000
COUNTER = BASE + 0xFC
OLD_NMI = (0x20, 0x9000)


def device(vendor, product, command=1, bar0=0, bar1=0):
    result = bytearray(256)
    struct.pack_into("<HHH", result, 0, vendor, product, command)
    struct.pack_into("<II", result, 0x10, bar0, bar1)
    return result


class Machine:
    def __init__(self, bridge=0x8231, revision=0x10, protected=False):
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map(0, 0x200000)
        self.config = {
            CH365: device(0x4348, 0x5049, command=0, bar0=BASE | 1),
            AUDIO: device(0x1106, 0x3058, bar1=LATCH | 1),
            BRIDGE: device(0x1106, bridge),
        }
        self.config[AUDIO][8] = revision
        self.config[AUDIO][0x42] = 0x19  # unrelated bits must be preserved
        self.config[AUDIO][0x48] = 0xA7  # disabled, SMI selected, mixing bit set
        self.original = {k: bytes(v) for k, v in self.config.items()}
        self.output = ""
        self.writes = []
        self.io = []
        # Model elapsed PCI clocks, not CPU instruction timing. Each I/O costs
        # 16 clocks; CH365's independent counter ticks once per 128 clocks.
        self.pci_cycles = 0
        self.io_cycles = []
        self.counter_read = lambda cycles: (cycles // 128) & 255
        self.events = {}
        self.fail = lambda operation, bdf, offset, count: None
        self.accesses = []
        self.pci_calls = []
        self.pci_present = True
        self.emm_signature = 0x84A5
        self.emm_checks = 0
        self.exit_code = None
        self.resident = False
        self.resident_end = None
        self.emm_table = None
        self.emm_accept = True
        self.installed = False
        self.old_nmi_calls = 0
        self.stop_address = None
        self.set_vector(2, *OLD_NMI)
        self.uc.mem_write(0x90020, b"\xcf")  # previous NMI handler: IRET
        self.set_vector(0x2F, 0x40, 0x9000)
        self.uc.mem_write(0x90040, b"\xcf")
        self.uc.hook_add(UC_HOOK_INTR, self.interrupt)
        self.uc.hook_add(UC_HOOK_INSN, self.in_port, None, 1, 0, UC_X86_INS_IN)
        self.uc.hook_add(UC_HOOK_INSN, self.out_port, None, 1, 0, UC_X86_INS_OUT)
        self.uc.hook_add(UC_HOOK_CODE, self.code)
        self.protected = protected

    def r(self, reg):
        return self.uc.reg_read(reg)

    def w(self, reg, value):
        self.uc.reg_write(reg, value)

    def cf(self, enabled):
        self.w(UC_X86_REG_EFLAGS, (self.r(UC_X86_REG_EFLAGS) & ~1) | bool(enabled))

    def vector(self, number):
        return struct.unpack("<HH", self.uc.mem_read(number * 4, 4))

    def set_vector(self, number, offset, segment):
        self.uc.mem_write(number * 4, struct.pack("<HH", offset, segment))

    def code(self, uc, address, size, data):
        if address == 0x90020:
            self.old_nmi_calls += 1
        if address == self.stop_address:
            uc.emu_stop()
        # Model the status reported in V86 mode; DOS and PCI calls below are
        # mocked, so no EMM386 monitor/GDT is actually running in this test.
        if self.protected and bytes(uc.mem_read(address, size)) == b"\x0f\x01\xe0":
            self.w(UC_X86_REG_AX, 1)  # SMSW AX: PE set
            self.w(UC_X86_REG_IP, self.r(UC_X86_REG_IP) + size)

    def in_port(self, uc, port, size, data):
        self.io.append(("in", port, size))
        self.pci_cycles += 16
        self.io_cycles.append(self.pci_cycles)
        for config in self.config.values():
            if struct.unpack_from("<HH", config) == (0x4348, 0x5049):
                bar = struct.unpack_from("<I", config, 0x10)[0] & ~3
                if port == bar + 0xFC:
                    assert size == 1, "CH365 counter is byte-sized"
                    return self.counter_read(self.pci_cycles) if config[4] & 1 else 0xFF
        return self.events.get(port, 0x10)

    def out_port(self, uc, port, size, value, data):
        self.io.append(("out", port, size, value))
        self.pci_cycles += 16
        self.io_cycles.append(self.pci_cycles)

    def interrupt(self, uc, number, data):
        ax = self.r(UC_X86_REG_AX)
        ah, al = ax >> 8, ax & 255
        if number == 0x21:
            if ah == 9:
                address = self.r(UC_X86_REG_DS) * 16 + self.r(UC_X86_REG_DX)
                chars = bytes(uc.mem_read(address, 2048)).split(b"$", 1)[0]
                assert len(chars) < 2048, "unterminated DOS message"
                self.output += chars.decode("ascii")
            elif ah == 2:
                self.output += chr(self.r(UC_X86_REG_DL))
            elif ah == 0x35:
                offset, segment = self.vector(al)
                self.w(UC_X86_REG_BX, offset)
                self.w(UC_X86_REG_ES, segment)
            elif ah == 0x25:
                self.set_vector(al, self.r(UC_X86_REG_DX), self.r(UC_X86_REG_DS))
            elif ah == 0x49:
                self.cf(False)
            elif ah in (0x31, 0x4C):
                self.exit_code = al
                self.resident = ah == 0x31
                if self.resident:
                    self.resident_end = 0x10000 + self.r(UC_X86_REG_DX) * 16
                uc.emu_stop()
            else:
                raise AssertionError(f"unexpected DOS call {ax:04x}")
        elif number == 0x1A:
            self.pci_calls.append(ax)
            self.pci(ax)
        elif number == 0x67:
            assert ax == 0xFFA5
            self.emm_checks += 1
            self.w(UC_X86_REG_AX, self.emm_signature)
        elif number == 0x2F:
            if ax == 0xD7F0:
                if self.installed:
                    self.w(UC_X86_REG_AX, 0x504F)
            elif ax == 0x4A15:
                self.emm_table = (self.r(UC_X86_REG_EDX), self.r(UC_X86_REG_CX),
                                  self.r(UC_X86_REG_SI), self.r(UC_X86_REG_DI))
                self.cf(not self.emm_accept)
            else:
                raise AssertionError(f"unexpected multiplex call {ax:04x}")
        else:
            raise AssertionError(f"unexpected interrupt {number:02x} at {self.r(UC_X86_REG_IP):04x}")

    def pci(self, ax):
        self.cf(False)
        self.w(UC_X86_REG_AH, 0)
        if ax == 0xB101:
            self.w(UC_X86_REG_EDX, 0x20494350 if self.pci_present else 0)
            self.cf(not self.pci_present)
            return
        if ax == 0xB102:
            ids = (self.r(UC_X86_REG_DX), self.r(UC_X86_REG_CX))
            matches = sorted(k for k, v in self.config.items()
                             if struct.unpack_from("<HH", v) == ids)
            index = self.r(UC_X86_REG_SI)
            if index < len(matches):
                self.w(UC_X86_REG_BX, matches[index])
            else:
                self.w(UC_X86_REG_AH, 0x86)
                self.cf(True)
            return
        assert 0xB108 <= ax <= 0xB10D, f"unexpected PCI call {ax:04x}"
        bdf, offset = self.r(UC_X86_REG_BX), self.r(UC_X86_REG_DI)
        write = ax >= 0xB10B
        size = (1, 2, 4)[(ax - 0xB108) % 3]
        self.accesses.append(("write" if write else "read", bdf, offset))
        count = self.accesses.count(self.accesses[-1])
        failure = self.fail(self.accesses[-1][0], bdf, offset, count)
        if bdf not in self.config or failure in ("before", "ah_only"):
            self.w(UC_X86_REG_AH, 0x87)
            self.cf(failure != "ah_only")
            return
        if write:
            value = self.r(UC_X86_REG_ECX) & ((1 << (size * 8)) - 1)
            self.writes.append((bdf, offset, value))
            self.config[bdf][offset:offset + size] = value.to_bytes(size, "little")
            if bdf == AUDIO and offset in (0x42, 0x48):
                # A live trap must never point to the old/freed NMI handler.
                if self.config[AUDIO][0x42] & 4 and not self.config[AUDIO][0x48] & 1:
                    assert self.vector(2)[1] == 0x1000
        else:
            value = int.from_bytes(self.config[bdf][offset:offset + size], "little")
            if failure == "mismatch":
                value ^= 1
            reg = {1: UC_X86_REG_CL, 2: UC_X86_REG_CX, 4: UC_X86_REG_ECX}[size]
            self.w(reg, value)
        if failure == "after":
            self.w(UC_X86_REG_AH, 0x87)
            self.cf(True)

    def install(self, args="/VIA", flags=0x202):
        image = (DOS / "pciopl3.com").read_bytes()
        self.uc.mem_write(0x10100, image)
        tail = (" " + args).encode("ascii") if args else b""
        self.uc.mem_write(0x10080, bytes([len(tail)]) + tail + b"\r")
        self.uc.mem_write(0x1002C, struct.pack("<H", 0xA000))
        for reg in (UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS):
            self.w(reg, 0x1000)
        self.w(UC_X86_REG_SP, 0xFFFE)
        self.w(UC_X86_REG_EFLAGS, flags)
        self.uc.emu_start(0x10100, 0x200000, count=500000)
        assert self.exit_code is not None, "driver did not terminate"
        if self.resident:
            # DOS can reuse everything above the kept paragraphs immediately.
            # Poison it to catch handlers referring to discarded init data.
            end = 0x10100 + len(image)
            self.uc.mem_write(self.resident_end, b"\xCC" * (end - self.resident_end))
        return self

    def invoke_nmi(self, status=1, index=0x20, value=0xAB,
                   ebx=0xFEDCBA98, expected_ebx=None):
        self.events = {LATCH: status, LATCH + 2: index, LATCH + 1: value}
        self.io.clear()
        self.io_cycles.clear()
        registers = {
            UC_X86_REG_EAX: 0x87654321, UC_X86_REG_EBX: ebx,
            UC_X86_REG_ECX: 0x76543210, UC_X86_REG_EDX: 0x89ABCDEF,
            UC_X86_REG_ESI: 0x11223344, UC_X86_REG_EDI: 0x55667788,
            UC_X86_REG_EBP: 0x99887766, UC_X86_REG_ESP: 0x1234F000,
            UC_X86_REG_DS: 0x3000, UC_X86_REG_ES: 0x4000,
            UC_X86_REG_FS: 0x5000, UC_X86_REG_GS: 0x6000,
            UC_X86_REG_SS: 0x7000,
        }
        for reg, initial in registers.items():
            self.w(reg, initial)
        flags = 0xE47  # IF, DF, OF, ZF, PF, CF: handler must restore all
        self.uc.mem_write(0x7EFFA, struct.pack("<HHH", 0x120, 0x8000, flags))
        self.w(UC_X86_REG_ESP, 0x1234EFFA)
        self.w(UC_X86_REG_EFLAGS, flags & ~0x300)
        offset, segment = self.vector(2)
        assert segment * 16 + offset < self.resident_end
        self.w(UC_X86_REG_CS, segment)
        self.stop_address = 0x80120
        self.uc.emu_start(segment * 16 + offset, 0x200000, count=10000)
        assert self.r(UC_X86_REG_CS) == 0x8000
        assert self.r(UC_X86_REG_IP) == 0x120
        if expected_ebx is not None:
            registers[UC_X86_REG_EBX] = expected_ebx
        for reg, initial in registers.items():
            assert self.r(reg) == initial, (reg, hex(self.r(reg)), hex(initial))
        assert self.r(UC_X86_REG_EFLAGS) & 0xFFFF == flags
        return self.io

    def invoke_emm_io(self, source, output, value=0xAB):
        _, count, table, _ = self.emm_table
        entries = struct.unpack("<" + "HH" * count, self.uc.mem_read(0x10000 + table, count * 4))
        handler = dict(zip(entries[::2], entries[1::2]))[source]
        self.io.clear()
        self.io_cycles.clear()
        before = {UC_X86_REG_EAX: 0x12345600 | value, UC_X86_REG_EBX: 0x76543210,
                  UC_X86_REG_ECX: 4 if output else 0, UC_X86_REG_EDX: 0x87650000 | source}
        for reg, initial in before.items():
            self.w(reg, initial)
        self.w(UC_X86_REG_SS, 0x7000)
        self.w(UC_X86_REG_ESP, 0xF000)
        self.uc.mem_write(0x7F000, struct.pack("<HH", 0x120, 0x8000))
        self.w(UC_X86_REG_CS, 0x1000)
        self.stop_address = 0x80120
        self.uc.emu_start(0x10000 + handler, 0x200000, count=10000)
        assert self.r(UC_X86_REG_CS) == 0x8000
        assert self.r(UC_X86_REG_IP) == 0x120
        assert self.r(UC_X86_REG_ESP) == 0xF004
        if not output:
            before[UC_X86_REG_EAX] = 0x1234565A
        for reg, initial in before.items():
            assert self.r(reg) == initial
        assert not self.r(UC_X86_REG_EFLAGS) & 1
        return self.io


class DriverTests(unittest.TestCase):
    def test_via_image_copy_with_direction_flag_set(self):
        # Backend loading must copy forward regardless of the incoming DF.
        # install() poisons the discarded source image before invoking NMI.
        m = Machine().install("/VIA", flags=0x602)
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertLessEqual(m.resident_end - 0x10000, 688)
        for bank in (1, 2):
            io = m.invoke_nmi(bank)
            port = BASE + (bank - 1) * 2
            self.assertEqual([event for event in io if event[0] == "out"],
                             [("out", port, 1, 0x20), ("out", port + 1, 1, 0xAB)])

    def assert_via_write_spacing(self, m, base=BASE):
        writes = [i for i, event in enumerate(m.io) if event[0] == "out"]
        self.assertEqual(len(writes), 2)
        # Address -> data and data -> return both need a complete counter
        # period, including when the first tick occurs immediately after IN.
        for start, end in zip(writes, writes[1:] + [len(m.io)]):
            end_cycles = m.io_cycles[end] if end < len(m.io) else m.pci_cycles
            self.assertGreaterEqual(end_cycles - m.io_cycles[start], 128)
            self.assertIn(("in", base + 0xFC, 1), m.io[start + 1:end])

    def test_chipset_families_and_revisions(self):
        for bridge, revision in ((0x686, 0), (0x686, 0x10), (0x686, 0x20),
                                 (0x686, 0x40), (0x8231, 0x10)):
            with self.subTest(bridge=bridge, revision=revision):
                m = Machine(bridge, revision).install()
                self.assertEqual(m.exit_code, 0, m.output)
                self.assertTrue(m.resident)
                self.assertLessEqual(m.resident_end - 0x10000, 688)
                self.assertEqual(m.config[AUDIO][0x42], 0x1D)
                self.assertEqual(m.config[AUDIO][0x48], 0xA2)
                self.assertEqual(m.config[CH365][4], 1)
                self.assertIsNone(m.emm_table)

    def test_latched_writes_context_and_repeated_nmis(self):
        for wait in (0, 1, 2, 255):
            m = Machine().install(f"/VIA /W:{wait}")
            self.assertEqual(m.exit_code, 0, m.output)
            for bank, index, value in ((1, 0x20, 0xAB), (2, 5, 1), (1, 0x40, 0), (2, 0xFF, 0xFF)):
                with self.subTest(wait=wait, bank=bank, index=index, value=value):
                    io = m.invoke_nmi(bank, index, value)
                    self.assert_via_write_spacing(m)
                    port = BASE + (bank - 1) * 2
                    ordinary_io = [event for event in io if event != ("in", COUNTER, 1)]
                    self.assertEqual(ordinary_io, [("in", LATCH, 1), ("in", LATCH + 2, 1),
                                          ("in", LATCH + 1, 1), ("out", port, 1, index)]
                                     + [("in", 0x61, 1)] * wait
                                     + [("out", port + 1, 1, value)]
                                     + [("in", 0x61, 1)] * wait)
            self.assertEqual(m.old_nmi_calls, 0)

    def test_via_counter_phase_and_wraparound(self):
        for initial in (0, 254, 255):
            for phase in (0, 1, 15, 16, 111, 112, 126, 127):
                with self.subTest(initial=initial, phase=phase):
                    m = Machine().install("/VIA /W:0")
                    m.pci_cycles = initial * 128 + phase
                    for bank in (1, 2):
                        m.invoke_nmi(bank, 0x20, 0xAB)
                        self.assert_via_write_spacing(m)
                        self.assertNotIn(("in", 0x61, 1), m.io)

    def test_via_bx_compatibility_preserves_other_context(self):
        for wait in (0, 1, 255):
            m = Machine().install(f"/VIA /W:{wait}")
            for status in (1, 2, 0xFD, 0xFE):
                for bx in (0x388, 0x389, 0x12340388, 0xABCD0389,
                           0x387, 0x38A, 0x38B, 27, 0xFEDCBA98):
                    with self.subTest(wait=wait, status=status, ebx=hex(bx)):
                        expected = ((bx & 0xFFFF0000) | 0x10
                                    if (bx & 0xFFFF) in (0x388, 0x389) else bx)
                        m.invoke_nmi(status, ebx=bx, expected_ebx=expected)
                        self.assert_via_write_spacing(m)
            for status in (0, 3, 0xFC, 0xFF):
                m.invoke_nmi(status, ebx=0x12340388)

    def test_via_counter_preflight_failure_rolls_back(self):
        readers = (
            lambda cycles: 0,
            lambda cycles: 0xFF,  # missing register/open bus
            lambda cycles: min(cycles // 128, 1),  # moves only once, then stops
        )
        for reader in readers:
            for command in (0, 1):
                with self.subTest(reader=readers.index(reader), command=command):
                    m = Machine()
                    m.config[CH365][4] = command
                    original = {k: bytes(v) for k, v in m.config.items()}
                    m.counter_read = reader
                    m.install("/VIA /W:255")
                    self.assertEqual(m.exit_code, 6, m.output)
                    self.assertIn("timing counter is not advancing", m.output)
                    self.assertFalse(m.resident)
                    self.assertEqual({k: bytes(v) for k, v in m.config.items()}, original)
                    self.assertEqual(m.vector(2), OLD_NMI)
                    self.assertEqual(m.vector(0x2F), (0x40, 0x9000))
                    self.assertFalse(any(bdf == AUDIO for bdf, _, _ in m.writes))
                    self.assertTrue(m.io)
                    self.assertTrue(all(event == ("in", COUNTER, 1) for event in m.io))
                    self.assertLessEqual(len(m.io), 257)

    def test_via_counter_stall_does_not_hang_nmi_or_resume_writes(self):
        for fail_after in (1, 2):
            with self.subTest(fail_after=fail_after):
                m = Machine().install("/VIA /W:0")
                def stop_counter(cycles):
                    writes = sum(event[0] == "out" for event in m.io)
                    return 0xFF if writes >= fail_after else (cycles // 128) & 255
                m.counter_read = stop_counter
                m.invoke_nmi(2, 5, 1, ebx=0x12340388)  # no BX change on failure
                writes = [event for event in m.io if event[0] == "out"]
                self.assertEqual(writes, [("out", BASE + 2, 1, 5),
                                          ("out", BASE + 3, 1, 1)][:fail_after])
                self.assertLessEqual(m.io.count(("in", COUNTER, 1)), 514)
                # Even recovery cannot resume a partly delivered stream.
                m.counter_read = lambda cycles: (cycles // 128) & 255
                for bank in (1, 2):
                    self.assertEqual(m.invoke_nmi(bank, ebx=0xABCD0389),
                                     [("in", LATCH, 1), ("in", LATCH + 2, 1),
                                      ("in", LATCH + 1, 1)])
                self.assertEqual(m.invoke_nmi(0), [("in", LATCH, 1)])
                self.assertEqual(m.old_nmi_calls, 1)

    def test_unrelated_nmis_chain_without_writes(self):
        m = Machine().install()
        for count, status in enumerate((0, 3, 0xFC, 0xFF), 1):
            self.assertEqual(m.invoke_nmi(status), [("in", LATCH, 1)])
            self.assertEqual(m.old_nmi_calls, count)

    def test_case_insensitive_switch_and_ch365_selection(self):
        m = Machine()
        m.config[0x18] = device(0x4348, 0x5049, command=0, bar0=0xE001)
        m.install("-via /d=1 /w=0")
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertEqual(m.config[0x18][4], 1)
        self.assertEqual(m.config[CH365][4], 0)
        self.assertTrue(m.io)
        self.assertTrue(all(event == ("in", 0xE0FC, 1) for event in m.io))
        m.invoke_nmi(2, 5, 1)
        self.assert_via_write_spacing(m, base=0xE000)
        self.assertEqual([event for event in m.io if event[0] == "out"],
                         [("out", 0xE002, 1, 5), ("out", 0xE003, 1, 1)])

    def test_emm_zero_wait_does_not_require_ch365_counter(self):
        m = Machine(protected=True)
        m.counter_read = lambda cycles: 0xFF
        m.install("/EMM /W:0")
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertEqual(m.io, [])
        self.assertEqual(m.invoke_emm_io(0x388, True), [("out", BASE, 1, 0xAB)])
        m.events[BASE] = 0x5A
        self.assertEqual(m.invoke_emm_io(0x388, False), [("in", BASE, 1)])

    def test_bad_arguments_have_no_side_effects(self):
        for args in ("/V", "/VI", "/VIAX", "/VIA:1", "/VIA /L", "/L /VIA",
                     "/VIA /P:388", "/P:388 /VIA", "/VIA /W:256", "/VIA /D:0 /D:1",
                     "/E", "/EM", "/EMMX", "/EMM:1", "/EMM /VIA", "/VIA /EMM",
                     "/EMM /IOBP", "/IOBP /EMM"):
            with self.subTest(args=args):
                m = Machine().install(args)
                self.assertEqual(m.exit_code, 1, m.output)
                self.assertEqual(m.accesses, [])
                self.assertEqual(m.writes, [])
                self.assertEqual(m.vector(2), OLD_NMI)

    def test_via_accepts_real_and_v86_status_without_emm_io_api(self):
        # Only SMSW status is modeled, not actual EMM386 NMI reflection.
        # Exercise the retained handler as well.
        for protected in (False, True):
            with self.subTest(protected=protected):
                m = Machine(protected=protected)
                m.emm_accept = False  # VIA must not use EMM386's I/O API.
                m.install()
                self.assertEqual(m.exit_code, 0, m.output)
                self.assertTrue(m.resident)
                self.assertEqual(m.config[AUDIO][0x42], 0x1D)
                self.assertEqual(m.config[AUDIO][0x48], 0xA2)
                self.assertEqual(m.config[CH365][4], 1)
                self.assertEqual(m.emm_checks, 0)
                self.assertIsNone(m.emm_table)
                for bank in (1, 2):
                    io = m.invoke_nmi(bank, 0x20, 0xAB)
                    port = BASE + (bank - 1) * 2
                    self.assertEqual([event for event in io if event[0] == "out"],
                                     [("out", port, 1, 0x20), ("out", port + 1, 1, 0xAB)])
                    self.assert_via_write_spacing(m)

    def test_via_duplicate_guard(self):
        for protected in (False, True):
            with self.subTest(protected=protected):
                m = Machine(protected=protected)
                m.installed = True
                m.install()
                self.assertEqual(m.exit_code, 5)
                self.assertEqual(m.accesses, [])
                self.assertEqual(m.pci_calls, [])

    def test_numeric_argument_limits(self):
        for args in ("/W:", "/W:256", "/W:65535", "/W:65536", "/W:99999",
                     "/W:+1", "/W:-1", "/W:1x", "/D:256", "/D:65536",
                     "/P:", "/P:ff", "/P:0000", "/P:10000", "/P:00388",
                     "/P:00000", "/P:fffff", "/P:0x388", "/P:388h", "/P:38g"):
            with self.subTest(args=args):
                m = Machine(protected=True).install(args)
                self.assertEqual(m.exit_code, 1, m.output)
                self.assertEqual(m.accesses, [])
                self.assertIsNone(m.emm_table)

    def test_numeric_argument_leading_zeroes_and_port_order(self):
        args = "/D:000 /W:" + "0" * 40 + "255 /P:fFfF /P:0100 /P:FFFF"
        m = Machine(protected=True).install(args)
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertIn("CH365 index: 0; BAR0: C000", m.output)
        self.assertIn("Installed for ports: FFFFh, 0100h; IO wait cycles: 255", m.output)
        span, count, table, _ = m.emm_table
        self.assertEqual((span, count), (0xFFFF0100, 2))
        entries = struct.unpack("<HHHH", m.uc.mem_read(0x10000 + table, 8))
        self.assertEqual(entries[::2], (0xFFFF, 0x100))

    def test_port_alias_expansion_order_and_io(self):
        adl = [0x388, 0x389, 0x38A, 0x38B]
        sb220 = [0x220, 0x221, 0x222, 0x223, 0x228, 0x229]
        sb240 = [0x240, 0x241, 0x242, 0x243, 0x248, 0x249]
        cases = (
            ("/ADL", adl),
            ("/SB:220", sb220),
            ("/SB:240", sb240),
            ("/SB:260", [0x260, 0x261, 0x262, 0x263, 0x268, 0x269]),
            ("/SB:280", [0x280, 0x281, 0x282, 0x283, 0x288, 0x289]),
            ("-aDl -sB=0220 /P:228 /ADL", adl + sb220),
            ("/SB:240 /ADL", sb240 + adl),
            ("/P:38A /ADL /SB:220 /P:220",
             [0x38A, 0x388, 0x389, 0x38B] + sb220),
            ("/ADL /SB:220 /SB:240 /ADL /SB:220 /P:249", adl + sb220 + sb240),
        )
        for args, ports in cases:
            for legacy in (False, True):
                with self.subTest(args=args, legacy=legacy):
                    m = Machine(protected=True).install(
                        f"/EMM /W:0 {'/L' if legacy else ''} {args}")
                    self.assertEqual(m.exit_code, 0, m.output)
                    span, count, table, _ = m.emm_table
                    self.assertEqual((span, count),
                                     (max(ports) * 65536 + min(ports), len(ports)))
                    entries = struct.unpack(
                        "<" + "HH" * count, m.uc.mem_read(0x10000 + table, 4 * count))
                    self.assertEqual(list(entries[::2]), ports)
                    for index, port in enumerate(ports):
                        target = port if legacy else BASE + index
                        m.events[target] = 0x5A
                        self.assertEqual(m.invoke_emm_io(port, True),
                                         [("out", target, 1, 0xAB)])
                        self.assertEqual(m.invoke_emm_io(port, False),
                                         [("in", target, 1)])
                    if legacy:
                        self.assertEqual(m.pci_calls, [])

    def test_bad_port_aliases_have_no_side_effects(self):
        for args in ("/A", "/AD", "/ADLX", "/ADL:1", "/ADL=",
                     "/ADL/SB:220", "/S", "/SB", "/SB:", "/SX:220", "/S:220",
                     "/SB220", "/SB:210", "/SB:250", "/SB:270", "/SB:290",
                     "/SB:0x220", "/SB:220h",
                     "/SB:220x", "/SB:00220", "/SB:10000", "/SB:+220", "/SB:-220",
                     "/VIA /ADL", "/ADL /VIA", "/VIA /SB:220", "/SB:240 /VIA"):
            with self.subTest(args=args):
                m = Machine().install(args)
                self.assertEqual(m.exit_code, 1, m.output)
                self.assertEqual(m.pci_calls, [])
                self.assertEqual(m.writes, [])
                self.assertIsNone(m.emm_table)
                self.assertEqual(m.vector(2), OLD_NMI)

    def test_port_aliases_share_sixteen_port_limit(self):
        # Overflow through /P, the four-port range, or the final SB pair.
        for args in ("/ADL /SB:220 /SB:240 /P:300",
                     "/SB:220 /SB:240 /P:300 /ADL",
                     "/ADL /SB:220 /P:300 /SB:240"):
            with self.subTest(args=args):
                m = Machine(protected=True).install(args)
                self.assertEqual(m.exit_code, 1, m.output)
                self.assertIn("too many /P ports", m.output)
                self.assertEqual(m.pci_calls, [])
                self.assertEqual(m.writes, [])
                self.assertIsNone(m.emm_table)

    def test_preflight_rejections(self):
        def bar(m, bdf, offset, value):
            struct.pack_into("<I", m.config[bdf], offset, value)
        cases = [
            lambda m: m.config.pop(AUDIO),
            lambda m: m.config.update({0x95: device(0x1106, 0x3058)}),
            lambda m: m.config.update({BRIDGE: device(0x1106, 0x3177)}),
            lambda m: m.config.update({BRIDGE: device(0x1234, 0x8231)}),
            lambda m: m.config[AUDIO].__setitem__(4, 0),
            lambda m: bar(m, AUDIO, 0x14, 0),
            lambda m: bar(m, AUDIO, 0x14, 0x10001),
            lambda m: bar(m, AUDIO, 0x14, BASE + 0xF1),
            lambda m: bar(m, AUDIO, 0x14, 0x389),
            lambda m: bar(m, CH365, 0x10, 0x301),
            lambda m: bar(m, CH365, 0x10, 0xFFF1),
            lambda m: (m.config[AUDIO].__setitem__(0x42, 4), m.config[AUDIO].__setitem__(0x48, 0)),
            lambda m: m.config.update({0x18: device(0x4348, 0x5049)}),
        ]
        for index, modify in enumerate(cases):
            with self.subTest(case=index):
                m = Machine()
                modify(m)
                m.install()
                self.assertEqual(m.exit_code, 6, m.output)
                self.assertEqual(m.writes, [])
                self.assertEqual(m.vector(2), OLD_NMI)

    def test_each_setup_write_failure_rolls_back(self):
        for target in ((CH365, 4, 1), (AUDIO, 0x48, 1), (AUDIO, 0x42, 1), (AUDIO, 0x48, 2)):
            for failure in ("before", "after", "ah_only"):
                with self.subTest(target=target, failure=failure):
                    m = Machine()
                    m.fail = lambda op, bdf, off, count: failure if op == "write" and (bdf, off, count) == target else None
                    m.install()
                    self.assertEqual(m.exit_code, 6, m.output)
                    self.assertFalse(m.resident)
                    self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)
                    self.assertEqual(m.vector(2), OLD_NMI)
                    self.assertEqual(m.vector(0x2F), (0x40, 0x9000))

    def test_readback_mismatch_rolls_back(self):
        m = Machine()
        m.fail = lambda op, bdf, off, count: "mismatch" if (op, bdf, off, count) == ("read", AUDIO, 0x48, 3) else None
        m.install()
        self.assertEqual(m.exit_code, 6, m.output)
        self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)
        self.assertEqual(m.vector(2), OLD_NMI)

    def test_failed_rollback_retains_live_handler_and_command(self):
        m = Machine()
        def fail(op, bdf, off, count):
            if (op, bdf, off, count) == ("write", AUDIO, 0x48, 2):
                return "after"  # hardware enabled, BIOS reports error
            if op == "write" and bdf == AUDIO and off == 0x48 and count >= 3:
                return "before"  # cannot turn it off
        m.fail = fail
        m.install()
        self.assertEqual(m.exit_code, 8, m.output)
        self.assertTrue(m.resident)
        self.assertLessEqual(m.resident_end - 0x10000, 688)
        self.assertEqual(m.vector(2)[1], 0x1000)
        self.assertEqual(m.vector(0x2F)[1], 0x1000)
        self.assertEqual(m.config[CH365][4], 1)
        self.assertIn(("out", BASE + 1, 1, 0xAB), m.invoke_nmi())

    def test_default_still_requires_emm386(self):
        for args in ("", "/EMM", "/EMM /D:1"):
            for protected in (False, True):
                with self.subTest(args=args, protected=protected):
                    m = Machine(protected=protected)
                    m.emm_signature = 0
                    if "/D:1" in args:
                        m.config[0x18] = device(0x4348, 0x5049, command=0, bar0=0xE001)
                        selected = "CH365 index: 1; BAR0: E000"
                    else:
                        selected = "CH365 index: 0; BAR0: C000"
                    m.install(args)
                    self.assertEqual(m.exit_code, 3, m.output)
                    self.assertFalse(m.resident)
                    self.assertEqual(m.writes, [])
                    self.assertEqual(m.emm_checks, int(protected))
                    self.assertIsNone(m.emm_table)
                    self.assertEqual(m.output.count(selected), 1)
                    self.assertLess(m.output.index(selected), m.output.index("Error: Microsoft EMM386"))
                    self.assertEqual(m.pci_calls.count(0xB101), 1)
                    self.assertEqual(m.vector(0x2F), (0x40, 0x9000))

    def test_pci_errors_precede_backend_checks(self):
        cases = (
            (lambda m: setattr(m, "pci_present", False), "PCI BIOS is not available"),
            (lambda m: m.config.pop(CH365), "CH365 not found"),
            (lambda m: m.config.update({0x18: device(0x4348, 0x5049)}), "multiple CH365"),
            (lambda m: struct.pack_into("<I", m.config[CH365], 0x10, 0), "CH365 BAR0"),
            (lambda m: setattr(m, "fail", lambda *args: "before"), "PCI BIOS configuration access failed"),
        )
        for args in ("", "/EMM", "/VIA", "/IOBP"):
            for modify, message in cases:
                with self.subTest(args=args, message=message):
                    m = Machine(protected=True)
                    modify(m)
                    m.install(args)
                    self.assertEqual(m.exit_code, 6, m.output)
                    self.assertIn(message, m.output)
                    self.assertEqual(m.emm_checks, 0)
                    self.assertIsNone(m.emm_table)
                    self.assertEqual(m.writes, [])
                    self.assertEqual(m.vector(2), OLD_NMI)

    def test_legacy_emm_skips_pci_discovery(self):
        for protected in (False, True):
            m = Machine(protected=protected)
            m.pci_present = False
            m.config.clear()
            m.install("/EMM /L")
            self.assertEqual(m.exit_code, 0 if protected else 3, m.output)
            self.assertEqual(m.pci_calls, [])
            self.assertNotIn("CH365 index:", m.output)

    def test_emm_resident_memory_budget_and_full_dispatch_table(self):
        # Includes the PSP and paragraph rounding. The harness poisons freed
        # memory; exercise every entry of the largest table after truncation.
        ports = list(range(0x220, 0x230))
        m = Machine(protected=True).install(" ".join(f"/P:{p:X}" for p in ports))
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertLessEqual(m.resident_end - 0x10000, 448)
        end = m.emm_table[3]
        self.assertEqual((end + 15) // 16 * 16, m.resident_end - 0x10000)
        for index, port in enumerate(ports):
            m.events[BASE + index] = 0x5A
            self.assertEqual(m.invoke_emm_io(port, True),
                             [("out", BASE + index, 1, 0xAB), ("in", 0x61, 1)])
            self.assertEqual(m.invoke_emm_io(port, False),
                             [("in", BASE + index, 1), ("in", 0x61, 1)])

    def test_emm386_redirect_and_legacy_regression(self):
        for args, ports in (("", [0x388, 0x389, 0x38A, 0x38B]),
                            ("/EMM", [0x388, 0x389, 0x38A, 0x38B]),
                            ("/EMM /EMM", [0x388, 0x389, 0x38A, 0x38B]),
                            ("-eMm /D:0 /W:0 /P:38A /P:388", [0x38A, 0x388]),
                            ("/EMM /L /P:220 /P:221 /P:220", [0x220, 0x221]),
                            ("/L /P:220 /P:221 /P:220", [0x220, 0x221]),
                            ("/P:38A /P:388 /W:2", [0x38A, 0x388])):
            with self.subTest(args=args):
                m = Machine(protected=True).install(args)
                self.assertEqual(m.exit_code, 0, m.output)
                self.assertTrue(m.resident)
                span, count, table, end = m.emm_table
                self.assertEqual(span, max(ports) * 65536 + min(ports))
                self.assertEqual(count, len(ports))
                entries = struct.unpack("<" + "HH" * count, m.uc.mem_read(0x10000 + table, 4 * count))
                self.assertEqual(list(entries[::2]), ports)
                self.assertLess(0x10000 + end, m.resident_end + 1)
                self.assertEqual(m.vector(2), OLD_NMI)
                if "/L" in args:
                    self.assertEqual(m.writes, [])

    def test_emm386_rejection_restores_ch365(self):
        m = Machine(protected=True)
        m.emm_accept = False
        m.install("")
        self.assertEqual(m.exit_code, 4, m.output)
        self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)

    def test_emm386_read_write_handler_regression(self):
        for args, source, target in (("", 0x388, BASE), ("", 0x38B, BASE + 3),
                                     ("/EMM", 0x388, BASE),
                                     ("/EMM /L", 0x38B, 0x38B),
                                     ("/L", 0x38B, 0x38B),
                                     ("/P:38A /P:388", 0x388, BASE + 1)):
            with self.subTest(args=args, source=source):
                m = Machine(protected=True).install(args)
                m.events[target] = 0x5A
                self.assertEqual(m.invoke_emm_io(source, True),
                                 [("out", target, 1, 0xAB), ("in", 0x61, 1)])
                self.assertEqual(m.invoke_emm_io(source, False),
                                 [("in", target, 1), ("in", 0x61, 1)])


if __name__ == "__main__":
    unittest.main(verbosity=2)
