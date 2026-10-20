"""Execute the COM with modeled Debug Extensions and post-I/O #DB delivery.

Unicorn executes the real installer/handler instructions. This harness models
CPUID, CR4, DR0..DR7, GD faults, and the real-mode exception frame explicitly;
it does not prove that a physical CPU or DOS extender routes #DB as modeled.
"""
import struct
import unittest

from test_driver import Machine, BASE, CH365, OLD_NMI, device
from unicorn.x86_const import *

OLD_DEBUG = (0x60, 0x9000)
GPRS = (UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
        UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI)
DEBUG_REGS = {UC_X86_REG_DR0: 0, UC_X86_REG_DR1: 1, UC_X86_REG_DR2: 2,
              UC_X86_REG_DR3: 3, UC_X86_REG_DR6: 6, UC_X86_REG_DR7: 7}


class BreakpointMachine(Machine):
    def __init__(self, **kwargs):
        self.debug = {0: 0x11223344, 1: 0x22334455, 2: 0x33445566,
                      3: 0x44556677, 6: 0xFFFF0FF0, 7: 0x400}
        self.cr4 = 0x100
        self.cpuid_supported = True
        self.max_leaf = 1
        self.de = True
        self.cpuid_calls = []
        self.special_accesses = []
        self.special_write_fail = lambda name, value, count: None
        self.pending_hits = 0
        self.extra_hits = 0
        self.old_debug_calls = 0
        self.popfd_pending = False
        self.inject_nmi = False
        self.nmi_pending = False
        super().__init__(**kwargs)
        self.w(UC_X86_REG_IDTR, (0, 0, 0x3FF, 0))
        self.set_vector(1, *OLD_DEBUG)
        self.uc.mem_write(0x90060, b"\xcf")

    def r(self, reg):
        if reg in DEBUG_REGS:
            return self.debug[DEBUG_REGS[reg]]
        if reg == UC_X86_REG_CR4:
            return self.cr4
        return super().r(reg)

    def w(self, reg, value):
        if reg in DEBUG_REGS:
            self.debug[DEBUG_REGS[reg]] = value
        elif reg == UC_X86_REG_CR4:
            self.cr4 = value
        else:
            super().w(reg, value)

    def deliver(self, number):
        flags = self.r(UC_X86_REG_EFLAGS)
        esp = self.r(UC_X86_REG_ESP)
        sp = (esp - 6) & 0xFFFF
        self.uc.mem_write(self.r(UC_X86_REG_SS) * 16 + sp,
                          struct.pack("<HHH", self.r(UC_X86_REG_IP),
                                      self.r(UC_X86_REG_CS), flags & 0xFFFF))
        self.w(UC_X86_REG_ESP, (esp & 0xFFFF0000) | sp)
        self.w(UC_X86_REG_EFLAGS, flags & ~0x300)
        idtr = self.r(UC_X86_REG_IDTR)
        assert number * 4 + 3 <= idtr[2], "interrupt outside IDTR limit"
        offset, segment = struct.unpack(
            "<HH", self.uc.mem_read(idtr[1] + number * 4, 4))
        self.w(UC_X86_REG_CS, segment)
        self.w(UC_X86_REG_IP, offset)

    def code(self, uc, address, size, data):
        if self.popfd_pending and not self.cpuid_supported:
            self.w(UC_X86_REG_EFLAGS, self.r(UC_X86_REG_EFLAGS) & ~(1 << 21))
        self.popfd_pending = False
        if self.pending_hits:
            self.debug[6] |= self.pending_hits | self.extra_hits
            self.pending_hits = 0
            self.debug[7] &= ~0x2000  # CPU clears GD on #DB entry
            self.deliver(1)
            return
        if self.nmi_pending:
            self.nmi_pending = False
            self.deliver(2)
            return
        if address == 0x90060:
            self.old_debug_calls += 1
        super().code(uc, address, size, data)
        raw = bytes(uc.mem_read(address, size))
        self.popfd_pending = raw == b"\x66\x9d"
        if raw[:3] == b"\x0f\x01\x1e":  # LIDT [disp16]
            operand = struct.unpack_from("<H", raw, 3)[0]
            limit, base = struct.unpack(
                "<HI", uc.mem_read(self.r(UC_X86_REG_DS) * 16 + operand, 6))
            count = sum(op == "write" and name == "idtr"
                        for op, name, _ in self.special_accesses) + 1
            override = self.special_write_fail("idtr", (base, limit), count)
            self.special_accesses.append(("write", "idtr", (base, limit)))
            if override == "ignore":
                self.w(UC_X86_REG_IP, self.r(UC_X86_REG_IP) + size)
        elif raw == b"\x0f\xa2":
            assert self.cpuid_supported, "CPUID executed on an unsupported CPU"
            leaf = self.r(UC_X86_REG_EAX)
            self.cpuid_calls.append(leaf)
            self.w(UC_X86_REG_EAX, self.max_leaf if leaf == 0 else 0x500)
            self.w(UC_X86_REG_EDX, 4 if self.de else 0)
            self.w(UC_X86_REG_EBX, 0)
            self.w(UC_X86_REG_ECX, 0)
            self.w(UC_X86_REG_IP, self.r(UC_X86_REG_IP) + size)
        elif len(raw) == 3 and raw[:2] in (b"\x0f\x21", b"\x0f\x23",
                                          b"\x0f\x20", b"\x0f\x22"):
            debug = raw[1] in (0x21, 0x23)
            index = (raw[2] >> 3) & 7
            if not debug and index != 4:
                return
            if debug and self.debug[7] & 0x2000:
                self.debug[6] |= 0x2000
                self.debug[7] &= ~0x2000
                self.deliver(1)  # fault: resume at this MOV, not after it
                return
            reg = GPRS[raw[2] & 7]
            name = f"dr{index}" if debug else "cr4"
            write = raw[1] in (0x22, 0x23)
            if write:
                value = self.r(reg)
                count = sum(op == "write" and n == name
                            for op, n, _ in self.special_accesses) + 1
                override = self.special_write_fail(name, value, count)
                if override != "ignore":
                    value = value if override is None else override
                    if debug:
                        self.debug[index] = value
                    else:
                        self.cr4 = value
                self.special_accesses.append(("write", name, self.r(reg)))
                if debug and index == 6 and self.inject_nmi and self.resident:
                    self.inject_nmi = False
                    self.nmi_pending = True
            else:
                value = self.debug[index] if debug else self.cr4
                self.special_accesses.append(("read", name, value))
                self.w(reg, value)
            self.w(UC_X86_REG_IP, self.r(UC_X86_REG_IP) + size)

    def hit(self, port, size):
        hits = 0
        if self.cr4 & 8:
            for index in range(4):
                field = (self.debug[7] >> (16 + 4 * index)) & 15
                if not (self.debug[7] >> (2 * index)) & 3 or field & 3 != 2:
                    continue
                length = {0: 1, 1: 2, 3: 4}.get(field >> 2)
                assert length is not None, "invalid I/O breakpoint length"
                base = self.debug[index]
                assert base % length == 0, "unaligned breakpoint"
                if any(base <= p < base + length for p in range(port, port + size)):
                    hits |= 1 << index
        self.pending_hits |= hits

    def in_port(self, uc, port, size, data):
        value = super().in_port(uc, port, size, data)
        self.hit(port, size)
        return value

    def out_port(self, uc, port, size, value, data):
        super().out_port(uc, port, size, value, data)
        self.hit(port, size)

    def blocks(self):
        result = []
        for index in range(4):
            if (self.debug[7] >> (index * 2)) & 3:
                field = (self.debug[7] >> (16 + index * 4)) & 15
                assert field & 3 == 2
                result.append((self.debug[index], {0: 1, 1: 2, 3: 4}[field >> 2]))
        return result

    def run_io(self, port, output=True, value=0xAB, prefix=b"", inject=None,
               opcode=None, return_ip=0x122, interrupt=1):
        opcode = bytes([0xEE if output else 0xEC]) if opcode is None else opcode
        instruction = prefix + opcode
        start = (return_ip - len(instruction)) & 0xFFFF
        self.uc.mem_write(0x80000 + start, instruction)
        self.uc.mem_write(0x80000 + return_ip, b"\x90")
        # Calls reuse this code location with different IN/OUT encodings.
        self.uc.ctl_remove_cache(0x80000, 0x90000)
        before = {
            UC_X86_REG_EAX: 0x87654300 | value, UC_X86_REG_EBX: 0xFEDCBA98,
            UC_X86_REG_ECX: 0x76543210, UC_X86_REG_EDX: 0x89AB0000 | port,
            UC_X86_REG_ESI: 0x11223344, UC_X86_REG_EDI: 0x55667788,
            UC_X86_REG_EBP: 0x99887766, UC_X86_REG_ESP: 0x1234F000,
            UC_X86_REG_DS: 0x3000, UC_X86_REG_ES: 0x4000,
            UC_X86_REG_FS: 0x5000, UC_X86_REG_GS: 0x6000,
            UC_X86_REG_SS: 0x7000,
        }
        for reg, initial in before.items():
            self.w(reg, initial)
        self.w(UC_X86_REG_CS, 0x8000)
        self.w(UC_X86_REG_IP, start if inject is None else return_ip)
        flags = 0xE47
        self.w(UC_X86_REG_EFLAGS, flags)
        self.io.clear()
        self.stop_address = 0x80000 + return_ip
        if inject is not None:
            self.debug[6] = inject
            self.deliver(interrupt)
        self.uc.emu_start(self.r(UC_X86_REG_CS) * 16 + self.r(UC_X86_REG_IP),
                          0x200000, count=10000)
        assert self.r(UC_X86_REG_CS) == 0x8000
        assert self.r(UC_X86_REG_IP) == return_ip
        assert not self.pending_hits
        for reg, initial in before.items():
            if reg != UC_X86_REG_EAX:
                assert self.r(reg) == initial, (reg, hex(self.r(reg)), hex(initial))
        assert self.r(UC_X86_REG_EFLAGS) & 0xFFFF == flags
        return self.io, self.r(UC_X86_REG_EAX)


class IobpTests(unittest.TestCase):
    def test_overlapping_image_copy_with_direction_flag_set(self):
        # IOBP's destination overlaps its source: a backward copy corrupts
        # the image. Exercise both lengths after install() poisons freed RAM.
        for mode, budget in (("/IOBP", 528), ("/IOBP:IVT", 3376)):
            with self.subTest(mode=mode):
                m = BreakpointMachine().install(mode, flags=0x602)
                self.assertEqual(m.exit_code, 0, m.output)
                self.assertLessEqual(m.resident_end - 0x10000, budget)
                self.assertIn(("out", BASE, 1, 0xAB), m.run_io(0x388)[0])
                m.events[BASE] = 0x5A
                self.assertEqual(m.run_io(0x388, False)[1], 0x8765435A)

    def install(self, args="/IOBP", **kwargs):
        m = BreakpointMachine(**kwargs)
        m.install(args)
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertTrue(m.resident)
        return m

    def test_default_install_and_unused_registers(self):
        m = self.install()
        self.assertEqual(m.blocks(), [(0x388, 4)])
        self.assertEqual(m.cr4, 0x108)
        self.assertEqual(m.debug[7], 0xE0702)
        self.assertEqual([m.debug[n] for n in (1, 2, 3)],
                         [0x22334455, 0x33445566, 0x44556677])
        self.assertEqual(m.vector(2), OLD_NMI)
        self.assertEqual(m.vector(1)[1], 0x1000)
        self.assertIsNone(m.emm_table)
        self.assertIn("blocks: 1", m.output)
        self.assertEqual(m.config[CH365][4], 1)

    def test_order_alignment_duplicates_and_boundaries(self):
        cases = [
            ([0x389, 0x38A, 0x38B, 0x38C], [(0x389, 1), (0x38A, 2), (0x38C, 1)]),
            ([0x388, 0x38A, 0x389, 0x38B], [(p, 1) for p in (0x388, 0x38A, 0x389, 0x38B)]),
            ([0x38B, 0x38A, 0x389, 0x388], [(p, 1) for p in (0x38B, 0x38A, 0x389, 0x388)]),
            ([0x388, 0x389, 0x388, 0x38A, 0x38B], [(0x388, 4)]),
            ([0xFFFF, 0x100, 0x101], [(0xFFFF, 1), (0x100, 2)]),
            ([0xFFFC, 0xFFFD, 0xFFFE, 0xFFFF], [(0xFFFC, 4)]),
            ([0xFFFE, 0xFFFF], [(0xFFFE, 2)]),
            ([0x220, 0x221, 0x222], [(0x220, 2), (0x222, 1)]),
        ]
        for ports, blocks in cases:
            with self.subTest(ports=ports):
                m = self.install("/IOBP " + " ".join(f"/P:{p:X}" for p in ports))
                self.assertEqual(m.blocks(), blocks)
                unique = list(dict.fromkeys(ports))
                for offset, port in enumerate(unique):
                    io, eax = m.run_io(port)
                    self.assertEqual(io, [("out", port, 1, 0xAB),
                                          ("out", BASE + offset, 1, 0xAB), ("in", 0x61, 1)])
                    self.assertEqual(eax, 0x876543AB)

    def test_sixteen_ports_fit_four_blocks(self):
        # Keep the DOS command tail within 126 characters.
        ports = list(range(0x220, 0x228)) + list(range(0x388, 0x390))
        m = self.install("/IOBP " + " ".join(f"/P:{p:X}" for p in ports))
        self.assertEqual(m.blocks(), [(0x220, 4), (0x224, 4), (0x388, 4), (0x38C, 4)])
        for offset, port in enumerate(ports):
            self.assertIn(("out", BASE + offset, 1, 0xAB), m.run_io(port)[0])
        self.assertLessEqual(m.resident_end - 0x10000, 528)

    def test_adl_and_sb_aliases_forward_fm_and_leave_dsp_untrapped(self):
        for mode in ("/IOBP", "/IOBP:IVT"):
            for base in (0x220, 0x240, 0x260, 0x280):
                for legacy in (False, True):
                    with self.subTest(mode=mode, base=base, legacy=legacy):
                        m = self.install(
                            f"{mode} /W:0 {'/L' if legacy else ''} /ADL /SB:{base:X}")
                        self.assertEqual(m.blocks(), [(0x388, 4), (base, 4), (base + 8, 2)])
                        ports = list(range(0x388, 0x38C)) + [
                            base + offset for offset in (0, 1, 2, 3, 8, 9)]
                        for index, port in enumerate(ports):
                            target = port if legacy else BASE + index
                            m.events[port] = 0x96
                            m.events[target] = 0x5A
                            outputs = [("out", port, 1, 0xAB)]
                            inputs = [("in", port, 1)]
                            if not legacy:
                                outputs.append(("out", target, 1, 0xAB))
                                inputs.append(("in", target, 1))
                                # PCI-OPL3 wires only A0/A1 to the YMF262.
                                self.assertEqual(index & 3, port & 3)
                            self.assertEqual(m.run_io(port), (outputs, 0x876543AB))
                            self.assertEqual(m.run_io(port, False), (inputs, 0x8765435A))
                        for offset in (4, 5, 6, 0xA, 0xC, 0xE, 0xF):
                            port = base + offset
                            m.events[port] = 0x96
                            self.assertEqual(m.run_io(port),
                                             ([("out", port, 1, 0xAB)], 0x876543AB))
                            self.assertEqual(m.run_io(port, False),
                                             ([("in", port, 1)], 0x87654396))
                        self.assertEqual(m.old_debug_calls, 0)

    def test_port_aliases_share_four_breakpoint_limit(self):
        for mode in ("/IOBP", "/IOBP:IVT"):
            m = self.install(f"{mode} /SB:220 /SB:240")
            self.assertEqual(m.blocks(), [(0x220, 4), (0x228, 2), (0x240, 4), (0x248, 2)])
            m = BreakpointMachine()
            original = dict(m.debug), m.cr4
            m.install(f"{mode} /ADL /SB:220 /SB:240")
            self.assertEqual(m.exit_code, 9, m.output)
            self.assertIn("require 5 I/O breakpoints", m.output)
            self.assertEqual((m.debug, m.cr4), original)
            self.assertEqual(m.special_accesses, [])
            self.assertEqual(m.writes, [])

    def test_too_many_blocks_reports_count_without_side_effects(self):
        for ports, count in (([0x388, 0x38A, 0x38C, 0x389, 0x38B], 5),
                             (list(range(0x221, 0x22D)), 5),
                             (list(range(0x300, 0x320, 2)), 16)):
            with self.subTest(ports=ports):
                m = BreakpointMachine()
                original = dict(m.debug), m.cr4
                m.install("/IOBP " + " ".join(f"/P:{p:X}" for p in ports))
                self.assertEqual(m.exit_code, 9, m.output)
                self.assertIn(f"require {count} I/O breakpoints", m.output)
                self.assertEqual((m.debug, m.cr4), original)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                self.assertIn("CH365 index: 0; BAR0: C000", m.output)
                self.assertEqual(m.accesses, [("read", CH365, 0x10), ("read", CH365, 4)])
                self.assertEqual(m.special_accesses, [])

    def test_reads_writes_delays_and_prefixes_preserve_context(self):
        for wait in (0, 1, 2, 255):
            m = self.install(f"/IOBP /W:{wait}")
            for offset in range(4):
                port = 0x388 + offset
                m.events[port] = 0x96
                m.events[BASE + offset] = 0x5A
                for prefix in (b"", b"\x66", b"\x67\x26"):
                    with self.subTest(wait=wait, port=port, prefix=prefix):
                        io, eax = m.run_io(port, prefix=prefix)
                        self.assertEqual(io, [("out", port, 1, 0xAB),
                                              ("out", BASE + offset, 1, 0xAB)]
                                         + [("in", 0x61, 1)] * wait)
                        self.assertEqual(eax, 0x876543AB)
                        io, eax = m.run_io(port, False, prefix=prefix)
                        self.assertEqual(io, [("in", port, 1), ("in", BASE + offset, 1)]
                                         + [("in", 0x61, 1)] * wait)
                        self.assertEqual(eax, 0x8765435A)
                        self.assertEqual(m.debug[6] & 15, 0)
            self.assertEqual(m.old_debug_calls, 0)

    def test_legacy_does_not_repeat_io_or_need_pci(self):
        m = BreakpointMachine()
        m.config.clear()
        m.install("/IOBP /L /P:220 /P:221 /W:2")
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertEqual(m.accesses, [])
        for port in (0x220, 0x221):
            m.events[port] = 0x5A
            self.assertEqual(m.run_io(port),
                             ([("out", port, 1, 0xAB)] + [("in", 0x61, 1)] * 2, 0x876543AB))
            self.assertEqual(m.run_io(port, False),
                             ([("in", port, 1)] + [("in", 0x61, 1)] * 2, 0x8765435A))

    def test_foreign_debug_events_and_combined_single_step(self):
        m = self.install()
        for status in (0xFFFF0FF0, 0xFFFF4FF0, 0xFFFF2FF0, 0xFFFF8FF0, 0xFFFF0FF8):
            with self.subTest(status=hex(status)):
                self.assertEqual(m.run_io(0x388, inject=status), ([], 0x876543AB))
                self.assertEqual(m.debug[6], status)
        self.assertEqual(m.old_debug_calls, 5)
        m.debug[6] = 0xFFFF0FF0
        m.extra_hits = 0x4000
        m.events[BASE] = 0x5A
        io, eax = m.run_io(0x388, False)
        self.assertEqual(eax, 0x8765435A)
        self.assertIn(("in", BASE, 1), io)
        self.assertEqual(m.old_debug_calls, 6)
        self.assertEqual(m.debug[6] & 0xE00F, 0x4000)

    def test_unselected_ports_and_unsupported_instructions(self):
        m = self.install("/IOBP /P:388 /P:38A")
        self.assertEqual(m.run_io(0x389), ([("out", 0x389, 1, 0xAB)], 0x876543AB))
        for opcode in (b"\xef", b"\x66\xef"):
            io, _ = m.run_io(0x388, opcode=opcode)
            self.assertEqual(len(io), 1)  # original wide OUT only
        self.assertEqual(m.old_debug_calls, 2)
        self.assertEqual(m.run_io(0x388, inject=0xFFFF0FF1, opcode=b"\x90")[0], [])
        self.assertEqual(m.run_io(0x389, inject=0xFFFF0FF1)[0], [])
        self.assertEqual(m.old_debug_calls, 4)

    def test_return_ip_wraps_at_segment_boundary(self):
        m = self.install()
        # Model the completed byte OUT at CS:FFFF, whose return IP is 0000.
        io, eax = m.run_io(0x388, inject=0xFFFF0FF1, return_ip=0)
        self.assertEqual(io, [("out", BASE, 1, 0xAB), ("in", 0x61, 1)])
        self.assertEqual(eax, 0x876543AB)

    def test_nmi_can_nest_a_second_io_breakpoint(self):
        for args in ("/IOBP", "/IOBP:IVT"):
            with self.subTest(args=args):
                m = self.install(args)
                # NMI saves its temporaries, writes the second bank, returns.
                m.uc.mem_write(0x90020, b"\x66\x50\x66\x52\xba\x8b\x03\xb0\x5c\xee\x66\x5a\x66\x58\xcf")
                m.inject_nmi = True
                io, eax = m.run_io(0x388)
                self.assertEqual(io, [("out", 0x388, 1, 0xAB), ("out", 0x38B, 1, 0x5C),
                                      ("out", BASE + 3, 1, 0x5C), ("in", 0x61, 1),
                                      ("out", BASE, 1, 0xAB), ("in", 0x61, 1)])
                self.assertEqual(eax, 0x876543AB)
                self.assertEqual(m.old_nmi_calls, 1)

    def test_private_ivt_survives_chips_data_pointer(self):
        m = self.install("/IOBP:IVT")
        self.assertEqual(m.vector(1), OLD_DEBUG)
        self.assertLessEqual(m.resident_end - 0x10000, 3376)
        # CC2.PAC writes a data pointer to 0000:0004 at file offsets
        # 02F3h/02F6h, then uses SD2.BIN's ordinary byte OPL I/O.
        # Execute equivalent direct IVT stores, without requiring game files.
        code = bytes.fromhex("31 c0 8e c0 bf 04 00 bb 2c 01 b9 00 40 "
                             "26 89 1d 26 89 4d 02")
        m.uc.mem_write(0x80000, code)
        m.w(UC_X86_REG_CS, 0x8000)
        m.uc.emu_start(0x80000, 0x80000 + len(code))
        data = b"game parameters, not an interrupt handler"
        m.uc.mem_write(0x4012C, data)
        m.events[BASE] = 0x5A
        self.assertIn(("out", BASE, 1, 0xAB), m.run_io(0x388)[0])
        self.assertEqual(m.run_io(0x388, False)[1], 0x8765435A)
        self.assertEqual(m.vector(1), (0x12C, 0x4000))
        self.assertEqual(bytes(m.uc.mem_read(0x4012C, len(data))), data)
        self.assertEqual(m.old_debug_calls, 0)

    def test_private_ivt_forwards_every_current_dos_vector(self):
        from unicorn import UC_HOOK_CODE
        m = self.install("/IOBP:IVT")
        entered = []
        def capture(uc, address, size, _):
            if address in (0x90080, 0x90090):
                entered.append((address, m.r(UC_X86_REG_EFLAGS) & 0xFFFF,
                                m.r(UC_X86_REG_ESP),
                                bytes(uc.mem_read(0x7EFFA, 6))))
        m.uc.hook_add(UC_HOOK_CODE, capture)
        for number in range(256):
            # Include software, BIOS/DOS, IRQ, NMI and foreign #DB vectors.
            # Replacing the destination twice catches stale copied vectors.
            for target in (0x80, 0x90):
                with self.subTest(number=number, target=target):
                    m.set_vector(number, target, 0x9000)
                    m.uc.mem_write(0x90000 + target, b"\xcf")
                    self.assertEqual(m.run_io(0x388, inject=0xFFFF0FF0,
                                              interrupt=number),
                                     ([], 0x876543AB))
                    address, flags, esp, frame = entered[-1]
                    self.assertEqual(address, 0x90000 + target)
                    self.assertEqual(esp, 0x1234EFFA)
                    self.assertEqual(frame, struct.pack("<HHH", 0x122, 0x8000, 0xE47))
                    if number != 1:  # #DB itself checks DR6, changing live flags
                        self.assertEqual(flags, 0xE47 & ~0x300)
        self.assertEqual(len(entered), 512)

    def test_private_ivt_forwarding_can_be_interrupted_by_nmi(self):
        from unicorn import UC_HOOK_CODE
        m = self.install("/IOBP:IVT")
        m.set_vector(0x60, 0x80, 0x9000)
        m.uc.mem_write(0x90080, b"\xcf")
        injected = []
        def inject(uc, address, size, _):
            # Interrupt the forwarding routine while its DS is temporarily 0.
            if (not injected and m.r(UC_X86_REG_CS) == 0x1000
                    and bytes(uc.mem_read(address, size)) == b"\x66\x8b\x07"):
                injected.append(address)
                m.nmi_pending = True
        m.uc.hook_add(UC_HOOK_CODE, inject)
        self.assertEqual(m.run_io(0x388, inject=0xFFFF0FF0, interrupt=0x60),
                         ([], 0x876543AB))
        self.assertEqual(len(injected), 1)
        self.assertEqual(m.old_nmi_calls, 1)

    def test_nonstandard_idtr_rejected_before_debug_or_vector_changes(self):
        for args in ("/IOBP", "/IOBP:IVT"):
            for base, limit in ((0x50000, 0x3FF), (0, 0x3FE)):
                m = BreakpointMachine()
                original = (0, base, limit, 0)
                m.w(UC_X86_REG_IDTR, original)
                m.install(args)
                self.assertEqual(m.exit_code, 9, m.output)
                self.assertIn("standard DOS interrupt table", m.output)
                self.assertEqual(m.r(UC_X86_REG_IDTR), original)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                self.assertEqual(m.special_accesses, [])
                self.assertEqual(m.writes, [])

    def test_private_ivt_setup_failures_restore_cpu_and_idtr(self):
        for target in ("idtr", "cr4", "dr0", "dr1", "dr2", "dr3", "dr7"):
            with self.subTest(target=target):
                m = BreakpointMachine()
                original = dict(m.debug), m.cr4, m.r(UC_X86_REG_IDTR)
                m.special_write_fail = lambda name, value, count: (
                    "ignore" if name == target and count == 1 else None)
                m.install("/IOBP:IVT /P:388 /P:38A /P:389 /P:38B")
                self.assertEqual(m.exit_code, 9, m.output)
                self.assertFalse(m.resident)
                self.assertEqual((m.debug, m.cr4, m.r(UC_X86_REG_IDTR)), original)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)

    def test_private_ivt_failed_rollback_keeps_table_and_stubs_resident(self):
        for target in ("idtr", "dr7"):
            with self.subTest(target=target):
                m = BreakpointMachine()
                def fail(name, value, count):
                    if (name == "dr1" and count == 1) or (name == target and count == 2):
                        return "ignore"
                m.special_write_fail = fail
                m.install("/IOBP:IVT /P:388 /P:38A")
                self.assertEqual(m.exit_code, 8, m.output)
                self.assertTrue(m.resident)
                self.assertLessEqual(m.resident_end - 0x10000, 3376)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                idtr = m.r(UC_X86_REG_IDTR)
                self.assertGreater(idtr[1], 0x10000)
                self.assertLess(idtr[1] + idtr[2], m.resident_end)
                # Exercise the retained forwarding code even if DR7 is off.
                self.assertEqual(m.run_io(0x388, inject=0xFFFF0FF0, interrupt=2),
                                 ([], 0x876543AB))
                self.assertEqual(m.old_nmi_calls, 1)

    def test_mode_cpu_and_presence_guards(self):
        m = BreakpointMachine(protected=True).install("/IOBP")
        self.assertEqual(m.exit_code, 7)
        self.assertEqual(m.cpuid_calls, [])
        self.assertLess(m.output.index("CH365 index: 0; BAR0: C000"),
                        m.output.index("Error: /IOBP requires real mode"))
        for setting in ("cpuid_supported", "de", "max_leaf"):
            m = BreakpointMachine()
            setattr(m, setting, False)
            m.install("/IOBP")
            self.assertEqual(m.exit_code, 9, m.output)
            self.assertEqual(m.special_accesses, [])
            self.assertEqual(m.accesses, [("read", CH365, 0x10), ("read", CH365, 4)])
            self.assertEqual(m.writes, [])
            self.assertLess(m.output.index("CH365 index: 0; BAR0: C000"),
                            m.output.index("Error: /IOBP requires CPU"))
            self.assertEqual(m.vector(1), OLD_DEBUG)
        m = BreakpointMachine()
        m.installed = True
        m.install("/IOBP")
        self.assertEqual(m.exit_code, 5)
        self.assertEqual(m.cpuid_calls, [])
        self.assertEqual(m.pci_calls, [])

    def test_busy_debug_registers_including_general_detect(self):
        for bits in (1, 2, 4, 0x80, 0x2000, 0x20FF):
            with self.subTest(bits=hex(bits)):
                m = BreakpointMachine()
                m.debug[7] |= bits
                original = dict(m.debug), m.cr4
                m.install("/IOBP")
                self.assertEqual(m.exit_code, 9, m.output)
                self.assertIn("debug registers are in use", m.output)
                self.assertEqual((m.debug, m.cr4), original)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                self.assertEqual(m.writes, [])
                self.assertEqual(m.old_debug_calls, 0)

    def test_ch365_overlap_rejected_before_debug_register_access(self):
        for port in (BASE, BASE + 3, BASE + 0xFF):
            m = BreakpointMachine().install(f"/IOBP /P:{port:X}")
            self.assertEqual(m.exit_code, 9, m.output)
            self.assertEqual(m.special_accesses, [])
            self.assertEqual(m.writes, [])
            self.assertEqual(m.vector(1), OLD_DEBUG)

    def test_case_device_selection_and_bad_arguments(self):
        m = BreakpointMachine()
        m.config[0x18] = device(0x4348, 0x5049, command=0, bar0=0xE001)
        m.install("-iObP /d=1 /w=0")
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertIn(("out", 0xE000, 1, 0xAB), m.run_io(0x388)[0])
        m = BreakpointMachine().install("-iObP:iVt /l /w:0")
        self.assertEqual(m.exit_code, 0, m.output)
        self.assertEqual(m.run_io(0x388)[0], [("out", 0x388, 1, 0xAB)])
        self.assertEqual(m.pci_calls, [])
        for args in ("/I", "/IO", "/IOB", "/IOBPx", "/IOBP:1", "/IOBP /VIA",
                     "/VIA /IOBP", "/IOBP /L /D:0", "/IOBP /P:61",
                     "/IOBP:", "/IOBP:I", "/IOBP:IV", "/IOBP:IVTx",
                     "/IOBP=IVT", "/IOBP:IVT /VIA", "/EMM /IOBP:IVT"):
            m = BreakpointMachine().install(args)
            self.assertEqual(m.exit_code, 1, m.output)
            self.assertEqual(m.special_accesses, [])
            self.assertEqual(m.accesses, [])

    def test_ch365_failure_restores_command_without_arming(self):
        for failure in ("before", "after", "ah_only", "mismatch"):
            m = BreakpointMachine()
            original = dict(m.debug), m.cr4
            if failure == "mismatch":
                m.fail = lambda op, bdf, off, count: "mismatch" if (op, bdf, off, count) == ("read", CH365, 4, 2) else None
            else:
                m.fail = lambda op, bdf, off, count: failure if (op, bdf, off, count) == ("write", CH365, 4, 1) else None
            m.install("/IOBP")
            self.assertEqual(m.exit_code, 6, m.output)
            self.assertEqual((m.debug, m.cr4), original)
            self.assertEqual(m.vector(1), OLD_DEBUG)
            self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)

    def test_cpu_setup_failure_restores_all_state(self):
        for target in ("cr4", "dr0", "dr1", "dr2", "dr3", "dr7"):
            with self.subTest(target=target):
                m = BreakpointMachine()
                m.debug[6] |= 0xE00F  # stale flags must also be restored
                original = dict(m.debug), m.cr4
                m.special_write_fail = lambda name, value, count: "ignore" if name == target and count == 1 else None
                m.install("/IOBP /P:388 /P:38A /P:389 /P:38B")
                self.assertEqual(m.exit_code, 9, m.output)
                self.assertFalse(m.resident)
                self.assertEqual((m.debug, m.cr4), original)
                self.assertEqual(m.vector(1), OLD_DEBUG)
                self.assertEqual(m.vector(0x2F), (0x40, 0x9000))
                self.assertEqual({k: bytes(v) for k, v in m.config.items()}, m.original)

    def test_failed_disarm_keeps_handler_resident(self):
        m = BreakpointMachine()
        def fail(name, value, count):
            if name == "dr1" and count == 1:
                return "ignore"
            if name == "dr7" and count == 2:
                return "ignore"
        m.special_write_fail = fail
        m.install("/IOBP /P:388 /P:38A")
        self.assertEqual(m.exit_code, 8, m.output)
        self.assertTrue(m.resident)
        self.assertLessEqual(m.resident_end - 0x10000, 528)
        self.assertEqual(m.vector(1)[1], 0x1000)
        self.assertEqual(m.vector(0x2F)[1], 0x1000)
        self.assertEqual(m.config[CH365][4], 1)
        self.assertIn(("out", BASE, 1, 0xAB), m.run_io(0x388)[0])


if __name__ == "__main__":
    unittest.main(verbosity=2)
