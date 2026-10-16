# PCI-OPL3 DOS driver

`PCIOPL3.COM` is a TSR that redirects AdLib/OPL3 ports to a PCI CH365 card
and adds extra wait cycles. A legacy mode adds only the wait cycles.

By default the driver uses the I/O virtualization API provided by Microsoft EMM386
v4.46 and newer. By default EMM386 traps ports `388h`-`38Bh`, calls the
resident handler in ring 0, and the handler performs byte I/O at CH365 BAR0
offsets `0`-`3`. For example, BAR0 `C000h` maps `388h` to `C000h`, `389h` to
`C001h`, through `38Bh` to `C003h`. After each access the handler reads legacy
motherboard port `61h` the configured number of times. This inserts real
slow I/O cycles without relying on a CPU-speed-dependent delay loop.

The optional `/VIA` mode uses the hardware FM-write trap in VIA VT82C686,
VT82C686A, VT82C686B and VT8231 south bridges. It forwards OPL register writes
through an NMI handler and does not need EMM386. This is an experimental
hardware backend: the assembled driver has emulator tests, but has not yet
been validated on a physical board.

## Requirements

- Intel 486 or newer
- Real DOS with Microsoft EMM386 v4.46 or newer active for the default and
  `/L` modes; true real mode without a V86 manager for `/VIA`
- PCI BIOS and a CH365 with an assigned I/O BAR0 below 64 KiB (default mode)
- Byte I/O accesses to the OPL ports

The driver is not intended for a Windows DOS box. Microsoft EMM386 reserves
its I/O virtualization API for V86 mode under bare DOS.

## Build

Open Watcom is expected in `C:\Dev\ow`:

```text
build.bat
```

The result is `PCIOPL3.COM`.

### Source layout

The driver is assembled as one `.COM` translation unit through `include`:

- `pciopl3.asm`: command-line parsing, the common ordered port list, shared
  I/O delay and presence handler, backend selection and TSR exit.
- `util.inc`: reusable DOS output helpers, bounded space skipping and unsigned
  decimal/hexadecimal 16-bit parsing. These routines take register arguments
  and have no driver-global or PSP dependencies. Key syntax, value/digit-count
  limits and mode compatibility remain in `pciopl3.asm`.
- `emm_res.inc` / `emm_init.inc`: EMM386's resident I/O handler and dispatch
  table, detection and installation. The installer builds the EMM386 table
  from the common port list; the parser does not store backend callbacks.
- `via_res.inc` / `via_init.inc`: VIA's resident NMI handler, chipset checks,
  FM-trap configuration and rollback.
- `pci_ch365.inc`: shared PCI BIOS discovery and CH365 BAR0 validation,
  command-register updates and rollback, independent of the selected backend.

All resident handlers and their data precede `resident_end`. Resident and
nonresident includes are grouped on either side of this boundary. The common
port list and installation code follow it and are discarded after installation.
Backend installers enter after the common presence check and jump to
`installation_ready` on success. Shared PCI/CH365 failures supply a DOS
message in `DS:DX` and jump to `pci_install_failed`. A future backend can use
the same port list and CH365 helpers with its own resident handler and setup.

## Install

Load EMM386 in `CONFIG.SYS`, for example:

```text
DEVICE=C:\DOS\HIMEM.SYS
DEVICE=C:\DOS\EMM386.EXE NOEMS
```

Then run the TSR from `AUTOEXEC.BAT` or the command prompt:

```text
PCIOPL3
```

The driver finds CH365 devices (`4348:5049`) through PCI BIOS, reads BAR0,
and enables PCI I/O decoding if necessary. If there is more than one CH365,
you must select one explicitly with `/D:n`, using its zero-based PCI BIOS
index (`0`-`255`):

```text
PCIOPL3 /D:1
```

This selects the second CH365. A missing device or invalid BAR0 stops
installation. The selected index and BAR0 are printed on success.

The optional wait count is the number of extra reads from port `61h` after
each OPL access:

```text
PCIOPL3 /W:2
```

Valid values are 0 through 255; the default is 1. Start with 1. Increase the
value only if a program's AdLib detection or register writes still fail.

Use `/L` for the previous wait-only mode, without PCI discovery or port
redirection:

```text
PCIOPL3 /L /W:2
```

Use `/P:hhhh` in either EMM386 mode to replace the default port list. Port numbers
are hexadecimal and must be in the range `0100h` through `FFFFh`; EMM386
reserves lower ports.
The switch may be repeated up to 16 times. Each switch specifies exactly one
I/O port:

```text
PCIOPL3 /L /P:220 /P:221 /P:222 /P:223 /P:388 /P:389 /P:38A /P:38B
```

In CH365 mode, ports map to consecutive BAR0 offsets in command-line order:

```text
PCIOPL3 /P:388 /P:220 /P:38A /P:222
```

With BAR0 `C000h`, this maps `388h` to `C000h`, `220h` to `C001h`, `38Ah`
to `C002h`, and `222h` to `C003h`. With `/L`, each port keeps its address.

Duplicate ports are ignored and do not consume a BAR0 offset. If no `/P`
switch is supplied, the driver uses `388h`, `389h`, `38Ah`, and `38Bh` in
that order. `/D` cannot be combined with `/L`.

The driver installs a private `INT 2Fh` presence check. Running `PCIOPL3`
again while an instance is resident is rejected before any new EMM386 handler
is registered, regardless of the second command's mode or parameters.

## VIA hardware trap, without EMM386

Boot DOS without EMM386, QEMM or Windows, enable onboard audio in the BIOS,
and run:

```text
PCIOPL3 /VIA
```

`/D:n` selects the CH365 as usual and `/W:n` sets the extra wait cycles after
each physical index/data write:

```text
PCIOPL3 /VIA /D:0 /W:2
```

`/VIA` cannot be combined with `/L` or `/P`. The hardware decode is fixed at
`388h`-`38Bh`. The card must not also claim these addresses through its own
legacy decoder; this driver does not reconfigure the card's PLD or jumpers.

Supported identification pairs are:

| South bridge | PCI function 0 | Audio function 5 |
| --- | --- | --- |
| VT82C686 / VT82C686A / VT82C686B | `1106:0686` | `1106:3058` |
| VT8231 (including VIA EPIA V) | `1106:8231` | `1106:3058` |

All these devices use the same FM-trap interface. Revision IDs do not select
different handlers. Later VIA south bridges with other IDs are rejected.
The installer requires exactly one matching audio function with PCI I/O
decoding enabled and a BIOS-assigned four-byte I/O BAR1 below 64 KiB. It
rejects overlaps with CH365's 256-byte BAR0 window and the fixed FM ports,
and refuses to replace an already active FM trap. It does not allocate PCI
resources, unhide a disabled audio function, or take over another FM TSR.

After hooking real-mode `INT 02h`, the driver enables FM decoding with PCI
function 5 register `42h`, bit 2. Register `48h` bit 0 is cleared to enable
the trap, and bit 2 is cleared to select NMI instead of SMI. Other bits are
preserved. The handler reads BAR1+0 (bank), BAR1+2 (register index), then
BAR1+1 (data), and writes the pair to CH365 BAR0+0/+1 or BAR0+2/+3. It uses a
private stack, preserves the interrupted registers, and chains unrelated
NMIs to the previous handler. No AC'97 synthesis, audio DMA or SMM code is
installed.

PCI writes are read back. On failure the installer restores VIA settings,
the original NMI vector, and any CH365 command-register change. If restoring
VIA settings fails, it keeps the NMI handler resident so an enabled trap
cannot call freed memory, prints a reboot request and returns errorlevel 8.
A separate warning reports failure to restore the CH365 command register.
The other exit codes are 0 (installed), 1 (arguments), 3 (EMM386 required),
4 (EMM386 rejected installation), 5 (already installed), 6 (PCI/device/setup
failure), and 7 (`/VIA` requested outside real mode).

### Hardware validation

1. Start with a clean DOS boot and `/VIA /W:1`. Record the printed bridge ID,
   FM trap BAR1 and CH365 BAR0. Re-running the driver must report that it is
   already installed.
2. Use an AdLib test/player to check detection, register writes and sustained
   playback, then an OPL3 test that exercises both banks and stereo output.
3. Check games that use OPL timer/status reads separately. `/VIA` forwards
   writes only: reads are answered by VIA's legacy FM logic, not by the
   physical YMF262. Increasing `/W` does not change that behavior.
4. Test protected-mode games separately. Their extenders own the protected-
   mode IDT; installing a real-mode NMI vector does not ensure those NMIs
   reach this handler. Support for arbitrary extenders is not implemented.
5. Reboot before switching backends or loading another VIA audio/FM driver.

## Software verification

After building, run the emulator tests with Python and Unicorn 2.x:

```text
python -m pip install --target .test-deps unicorn==2.1.4
python tests/test_driver.py
python tests/test_util.py
```

The tests execute `pciopl3.com` with modeled DOS/PCI BIOS calls and VIA latch
values. They cover chipset discovery, argument validation, both OPL banks,
register/stack preservation, NMI chaining, PCI failures and rollback, and
the existing EMM386 installation path. This does not emulate a VIA chipset's
NMI latency, FM timers, or a real DOS extender/EMM386 monitor.

The utility tests assemble `util.inc` independently of the driver and check
its documented register contracts, buffer bounds, numeric overflow and
inputs longer than 255 bytes. They also require Open Watcom in `WATCOM`
(default `C:\Dev\ow`); temporary fixture outputs go into `tests/__pycache__`.

## Limitations

- Neither backend implements unloading. Reboot to remove the TSR.
- The default and `/L` modes require EMM386 4.46+; MS-DOS 6.2 and later
  versions satisfy this.
- EMM386 has a documented bug for 32-bit I/O on trapped ports. OPL software
  should use normal byte `IN`/`OUT` instructions.
- DOS extenders which leave EMM386/VCPI and take control of protected mode can
  bypass this V86 I/O handler.
- `/VIA` supports FM writes, not arbitrary I/O-port virtualization or direct
  YMF262 status reads. It must be installed in real mode and is not a generic
  protected-mode NMI solution.

## Technical references

- Ralf Brown's Interrupt List: `INT 2Fh AX=4A15h`, install EMM386 I/O
  virtualization handler.
- Ralf Brown's Interrupt List: EMM386 I/O dispatch table and handler calling
  convention (tables 02815 and 02816).
- [WCH CH36x driver](https://github.com/WCHSoftGroup/ch36x_linux): CH365 PCI IDs
  and BAR0 I/O space.
- PCI BIOS: `INT 1Ah AX=B101h/B102h` (presence/device lookup),
  `B10Ah` (read BAR0), `B109h/B10Ch` (read/write command register).
- [VIA VT8231 data sheet, revision 2.32](https://www.bitsavers.org/components/viaTechnologies/VT8231_South_Bridge_rev_2.32_20040510.pdf):
  function 5 registers `42h`/`48h` (printed page 122) and FM-trap I/O
  registers (printed page 127).
- [VIA VT82C686A data sheet, revision 1.8](https://linux.mathematik.tu-darmstadt.de/pub/linux/mirrors/misc/alsa/manuals/via/VT82C686A%20SB%20datasheet%20rev%201.8.pdf):
  the same interface on printed pages 110 and 115.
- [via_ac97.866](https://github.com/oerg866/via_ac97.866): independent working
  use of the VIA NMI FM trap and the supported chipset list. This driver
  implements its own forwarding handler; it does not include that project's
  software OPL synthesizer or AC'97 playback engine.
