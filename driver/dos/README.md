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
through an NMI handler and does not need EMM386. Hardware testing has been
reported successful with Doom and Duke Nukem 3D without EMM386, and operation
with EMM386 loaded has also been confirmed on the tested system.

The optional `/IOBP` mode uses CPU Debug Extensions and a real-mode `INT 1`
handler to forward byte reads and writes. It needs neither EMM386 nor a VIA
chipset. This backend also has emulator tests and awaits physical validation.

## Requirements

- Intel 486 or newer
- Real DOS with Microsoft EMM386 v4.46 or newer active for the default and
  `/L` modes; true real mode without a V86 manager for `/IOBP`
- For `/VIA`, a DOS environment that delivers VIA NMIs to the installed
  DOS `INT 02h` handler; EMM386 is not required or rejected at installation
- CPU Debug Extensions (`CPUID.01h:EDX.DE`, normally Pentium/AMD K5 or newer)
  for `/IOBP`; ordinary 386/486 CPUs cannot use this backend
- PCI BIOS and a CH365 with an assigned I/O BAR0 below 64 KiB, except with `/L`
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
- `iobp_res.inc` / `iobp_init.inc`: CPU I/O-breakpoint handler, CPU/ownership
  checks, ordered port-block packing, debug-register setup and rollback.
- `pci_ch365.inc`: shared PCI BIOS discovery and CH365 BAR0 validation,
  command-register updates and rollback, independent of the selected backend.

Resident handlers are ordered EMM386, IOBP, VIA, with separate end labels.
`resident_limit` selects how much DOS keeps: EMM386 discards both later
backends, IOBP discards VIA, and VIA retains the full resident region through
`resident_end`. EMM386's registration uses the same selected boundary. Both
failed-rollback paths also retain enough memory for their live handler.
The common port list, `resident_limit` and installation code follow
`resident_end` and are discarded after installation.
Backend installers enter after the common presence check and read-only CH365
discovery (except `/L`), then jump to `installation_ready` on success.
Shared PCI/CH365 failures supply a DOS
message in `DS:DX` and jump to `pci_install_failed`. A future backend can use
the same port list and CH365 helpers with its own resident handler and setup.

### Resident memory

The current build retains these DOS block sizes, including the 256-byte PSP
and rounding up to 16-byte paragraphs, excluding the 16-byte DOS MCB:

| Backend | Resident block | Previously |
| --- | ---: | ---: |
| EMM386 (including `/L`) | 448 bytes | 1024 bytes |
| IOBP (including `/L`) | 656 bytes | 1024 bytes |
| VIA | 1024 bytes | 1024 bytes |

The environment block is freed in every resident exit path. These sizes
cover this driver's DOS allocation; an EMM386 monitor may use additional
internal memory. The size does not depend on the selected ports or wait count.
This layout avoids relocating live code: IOBP still retains the preceding
EMM386 code, and VIA retains both preceding backends and its private stack.
Discarding those prefixes would require relocation or separate binaries.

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

`/EMM` explicitly selects this default EMM386 backend, so `PCIOPL3 /EMM`
is equivalent to `PCIOPL3`. It accepts the same `/L`, `/D`, `/W` and `/P`
options described below. Explicit backend switches `/EMM`, `/VIA` and
`/IOBP` are mutually exclusive.

Before checking EMM386, VIA or CPU breakpoint support, the driver finds CH365
devices (`4348:5049`) through PCI BIOS and reads BAR0 and the command register.
This discovery phase does not write PCI configuration or install a handler.
PCI I/O decoding is enabled later, after the selected backend's checks pass.
If there is more than one CH365,
you must select one explicitly with `/D:n`, using its zero-based PCI BIOS
index (`0`-`255`):

```text
PCIOPL3 /D:1
```

This selects the second CH365. A missing device or invalid BAR0 stops
installation. The selected index and BAR0 are printed immediately after
discovery, even if the selected backend is unavailable. For example, running
without EMM386 can print `CH365 index: 0; BAR0: C000` followed by the EMM386
requirement error. PCI discovery errors take precedence over backend errors;
`/L` still skips PCI entirely, and an already installed instance is rejected
before any PCI discovery.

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

Use `/P:hhhh` in either EMM386 mode or with `/IOBP` to replace the default port
list. Port numbers are hexadecimal and must be in the range `0100h` through
`FFFFh`; EMM386 reserves lower ports, and `/IOBP` uses the same parser limits.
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
again while an instance is resident is rejected before any new backend
is registered, regardless of the second command's mode or parameters.

## CPU I/O breakpoints, without EMM386

Boot DOS without EMM386, QEMM, Windows, a debugger or another I/O-breakpoint
TSR, and run:

```text
PCIOPL3 /IOBP /W:1
```

`/D:n` selects the CH365 as usual. `/IOBP /L` adds only the wait cycles and
does not require PCI BIOS or a CH365. `/IOBP` cannot be combined with `/EMM`
or `/VIA`.

The installer processes the deduplicated `/P` list in command-line order,
without sorting it. At each position it takes the largest available block:

- Four consecutive ascending ports, with the first address divisible by 4.
- Otherwise two consecutive ascending ports, with an even first address.
- Otherwise one port.

At most four blocks fit in `DR0`-`DR3`. No unlisted ports are included to fill
gaps. The default `388h`-`38Bh` list uses one block. Examples below abbreviate
lists of individual `/P` switches; range syntax is not accepted:

| Ports in `/P` order | Blocks | Result |
| --- | --- | --- |
| `388,389,38A,38B` | `388..38B` | 1 breakpoint |
| `389,38A,38B,38C` | `389`, `38A..38B`, `38C` | 3 breakpoints |
| `388,38A,389,38B` | four single ports | 4 breakpoints |
| `220..227`, then `388..38F` | four aligned groups of four | 4 breakpoints |
| `388,38A,38C,389,38B` | five single ports | rejected |

Every port still maps to its position in the original list: with
`/P:389 /P:38A /P:38B /P:38C`, the destinations are `BAR0+0..3` despite the
three hardware blocks. Too many blocks are rejected before hardware changes,
with the required count printed. Reordering `/P` can reduce the block count,
but also changes the destination offsets. Choose the order deliberately.

The installer checks real mode and CPUID support before accessing CR4 or the
debug registers. It refuses any active hardware breakpoint or DR7 general-
detect protection, saves the original CPU state, and hooks `INT 1` before
enabling `CR4.DE` and I/O breakpoints. Unused DR0-DR3 registers are preserved.
In CH365 mode, no source port may overlap its entire 256-byte BAR0 window;
this also prevents the handler's own I/O from triggering itself.

An I/O breakpoint occurs **after the original instruction has executed**.
For `OUT DX,AL`, the handler forwards the saved byte to CH365. For `IN AL,DX`,
it reads CH365 and replaces only AL in the saved EAX, so programs receive the
physical YMF262 status. `/IOBP /L` performs only the delay: it never repeats
the original read or write. Other hardware decoding the source ports still
sees the original accesses, including any side effects. The driver does not
disable other cards' legacy decoders.

Only ordinary scalar byte `IN AL,DX` and `OUT DX,AL` are supported. Word,
dword and string I/O (`INS`, `OUTS`, including `REP`) are unsupported. The
handler preserves the interrupted context, acknowledges its own DR6 bits,
and chains unrelated debug events. A simultaneous single-step event is
chained after forwarding the I/O. It uses the interrupted stack and needs
42 bytes including the CPU frame; nested monitored I/O from an NMI needs
another such frame. It makes no BIOS/DOS calls.

CPU register writes are read back. Setup failures restore the CPU state,
the old `INT 1` vector, and any CH365 command-register change. If breakpoint
enables cannot be cleared during rollback, the handler remains resident and
the driver requests a reboot with errorlevel 8. Errorlevel 9 reports an
unsupported CPU, occupied debug registers, too many blocks, BAR0 overlap,
or a CPU setup failure with successful disarming. Errorlevel 7 means `/IOBP`
was requested outside real mode; shared PCI errors use errorlevel 6.

### Hardware validation

1. Boot clean DOS on a CPU with DE, install `/IOBP /W:1`, and record the CH365
   BAR0 and block count. A second installation must be rejected.
2. Check AdLib detection and timer/status reads, sustained playback, and OPL3
   bank switching/stereo. Measure the effect of the exception overhead,
   especially on programs which poll status in tight loops.
3. Check ordered and deliberately reordered `/P` lists, including a list
   requiring five blocks. Only install a port mapping suitable for the card.
4. Validate `/IOBP /L` separately on hardware decoding the original ports.
5. Reboot before starting a debugger, loading a V86 manager, or switching
   backends. Arbitrary DOS extenders are unsupported: they own the protected-
   mode IDT and may overwrite CR4/debug registers. A real-mode `INT 1` hook
   does not provide a protected-mode exception handler, so a game can crash.

## VIA hardware trap

Boot DOS, enable onboard audio in the BIOS, and run:

```text
PCIOPL3 /VIA
```

The installer accepts both real mode and DOS V86 environments such as
EMM386. It uses the VIA hardware trap rather than EMM386's I/O virtualization
API. Operation with EMM386 loaded has been confirmed on hardware. The monitor
must deliver NMIs to the installed DOS `INT 02h` handler and permit the
handler's port accesses; QEMM and other monitor configurations still need
validation. `/VIA /EMM` remains invalid: these select different backends,
while loading EMM386 in `CONFIG.SYS` does not select a backend.

`/D:n` selects the CH365 as usual and `/W:n` sets the extra wait cycles after
each physical index/data write:

```text
PCIOPL3 /VIA /D:0 /W:2
```

VIA reconstructs each index/data pair inside one NMI, so the program's
original delay between those writes does not reach the physical YMF262.
The handler therefore always waits on CH365's hardware counter at `BAR0+FCh`
after **each** physical index or data write, including with `/W:0`. The byte
counter increments every 128 PCI clocks (3.84 us at 33.3 MHz). Waiting for
an unsigned modulo-256 difference of at least two accounts for the unknown
initial phase and gives at least one full tick: about 3.84-7.68 us, plus
I/O/polling overhead, at 33.3 MHz. Even at CH365's maximum 40 MHz PCI clock,
the minimum is 3.2 us, above YMF262's required 32 master clocks (about
2.23 us at 14.32 MHz). `/W:n` adds its port `61h` reads after this mandatory
delay. EMM386 and I/O-breakpoint timing is unchanged.

The installer checks the counter after enabling CH365 I/O decoding and
before hooking or arming the VIA trap. A counter that does not advance by
two counts within 256 polls rejects installation with errorlevel 6 and
restores any CH365 command-register change. Runtime waits have the same
bound. On timeout, the NMI handler stops forwarding further FM writes until
reboot, while still draining VIA events and chaining unrelated NMIs. It
does not continue with an unverified delay or wait forever inside NMI.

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
failure), and 7 (`/IOBP` requested outside real mode). `/IOBP` also
uses code 9 for its CPU, ownership, port-block and setup checks.

### Hardware validation

1. Start with a clean DOS boot and `/VIA /W:1`. Record the printed bridge ID,
   FM trap BAR1 and CH365 BAR0. Re-running the driver must report that it is
   already installed.
2. Use an AdLib test/player to check detection, register writes and sustained
   playback, then an OPL3 test that exercises both banks and stereo output.
   Compare `/VIA /W:0` and `/VIA /W:1` across separate clean boots. Verify
   the physical index-to-data and data-to-next-index intervals on the card;
   both must meet the YMF262 minimum even with `/W:0`.
3. Check games that use OPL timer/status reads separately. `/VIA` forwards
   writes only: reads are answered by VIA's legacy FM logic, not by the
   physical YMF262. Increasing `/W` does not change that behavior.
4. Doom and Duke Nukem 3D have been reported working without EMM386, and
   operation with EMM386 loaded has also been confirmed. Test other games
   and monitor configurations separately: their extenders or V86 monitor
   must deliver NMIs to this handler.
5. Reboot before switching backends or loading another VIA audio/FM driver.

## Software verification

After building, run the emulator tests with Python and Unicorn 2.x:

```text
python -m pip install --target .test-deps unicorn==2.1.4
python tests/test_driver.py
python tests/test_iobp.py
python tests/test_util.py
```

The tests execute `pciopl3.com` with modeled DOS/PCI BIOS calls, VIA latch
values and a CH365 counter driven by modeled elapsed PCI clocks. They cover
counter phase and wraparound, mandatory spacing with `/W:0`, stalled-counter
installation rollback and bounded NMI failure handling, the selected card's
counter port, chipset discovery, argument validation, both OPL banks,
register/stack preservation, NMI chaining, PCI failures and rollback,
discovery before backend checks, and the existing EMM386 installation path.
Freed memory is overwritten before handler tests to detect references past
the selected resident boundary; EMM386 and IOBP also have memory budgets.
This does not emulate a VIA chipset's
NMI latency, FM timers, or a real DOS extender/EMM386 monitor.

The I/O-breakpoint tests execute the assembled installer and handler with
modeled CPUID, CR4/debug registers, GD faults and post-instruction `#DB`
delivery. They check ordered packing and alignment, all four breakpoint
slots, original and forwarded I/O, read-result replacement, delays, legacy
mode, context preservation, unrelated/combined debug events, nested NMI I/O,
ownership checks and rollback. These models do not verify physical CPU
breakpoint delivery or protected-mode compatibility.

The utility tests assemble `util.inc` independently of the driver and check
its documented register contracts, buffer bounds, numeric overflow and
inputs longer than 255 bytes. They also require Open Watcom in `WATCOM`
(default `C:\Dev\ow`); temporary fixture outputs go into `tests/__pycache__`.

## Limitations

- No backend implements unloading. Reboot to remove the TSR.
- The default and plain `/L` modes require EMM386 4.46+; MS-DOS 6.2 and later
  versions satisfy this.
- EMM386 has a documented bug for 32-bit I/O on trapped ports. OPL software
  should use normal byte `IN`/`OUT` instructions.
- DOS extenders which leave EMM386/VCPI and take control of protected mode can
  bypass this V86 I/O handler.
- `/VIA` supports FM writes, not arbitrary I/O-port virtualization or direct
  YMF262 status reads. It relies on the extender or V86 monitor to deliver
  NMIs to its DOS handler. EMM386 operation has been confirmed on the tested
  system; QEMM and other monitor configurations remain unverified.
- `/IOBP` requires DE, real mode and exclusive use of hardware breakpoints.
  It cannot suppress the original I/O and does not support arbitrary DOS
  extenders, debuggers, word/dword I/O or string I/O.

## Technical references

- [Intel SDM Volume 3B](https://www.intel.com/content/dam/support/us/en/documents/processors/pentium4/sb/253669.pdf):
  sections 18.2.4-18.2.5 (DR7 and aligned breakpoint ranges), 18.3.1.2
  (I/O traps after instruction completion), and 18.3.1.3 (general detect).
- [TNDYBP](https://github.com/wbcbz7/TNDYBP): inspiration for using CPU I/O
  breakpoints in real DOS. PCI-OPL3 implements its own handler and installer;
  no TNDYBP source code is included.
- Ralf Brown's Interrupt List: `INT 2Fh AX=4A15h`, install EMM386 I/O
  virtualization handler.
- Ralf Brown's Interrupt List: EMM386 I/O dispatch table and handler calling
  convention (tables 02815 and 02816).
- [WCH CH36x driver](https://github.com/WCHSoftGroup/ch36x_linux): CH365 PCI IDs
  and BAR0 I/O space.
- [CH365 data sheet](https://bitsavers.org/components/wch/_dataSheets/CH365DS1.PDF):
  counter at I/O offset `FCh` (page 6), maximum PCI clock (page 10), and the
  128-clock counter period (section 9.8.1, pages 18-19).
- [YMF262 data sheet, November 1994](https://www.bitsavers.org/components/yamaha/YMF262_199411.pdf):
  minimum 32-master-clock delays after address and data writes (page 4).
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
