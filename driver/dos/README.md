# PCI-OPL3 DOS driver

`PCIOPL3.COM` is a TSR that redirects AdLib/OPL3 ports to a PCI CH365 card
and adds extra wait cycles. A legacy mode adds only the wait cycles.

The driver uses the I/O virtualization API provided by Microsoft EMM386
v4.46 and newer. By default EMM386 traps ports `388h`-`38Bh`, calls the
resident handler in ring 0, and the handler performs byte I/O at CH365 BAR0
offsets `0`-`3`. For example, BAR0 `C000h` maps `388h` to `C000h`, `389h` to
`C001h`, through `38Bh` to `C003h`. After each access the handler reads legacy
motherboard port `61h` the configured number of times. This inserts real
slow I/O cycles without relying on a CPU-speed-dependent delay loop.

## Requirements

- Intel 486 or newer
- Real DOS with Microsoft EMM386 v4.46 or newer active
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

Use `/P:hhhh` in either mode to replace the default port list. Port numbers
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

## Limitations

- The EMM386 API has no public uninstall operation. Reboot to remove the TSR.
- EMM386 4.46+ is required; MS-DOS 6.2 and later versions satisfy this.
- EMM386 has a documented bug for 32-bit I/O on trapped ports. OPL software
  should use normal byte `IN`/`OUT` instructions.
- DOS extenders which leave EMM386/VCPI and take control of protected mode can
  bypass this V86 I/O handler.

## Technical references

- Ralf Brown's Interrupt List: `INT 2Fh AX=4A15h`, install EMM386 I/O
  virtualization handler.
- Ralf Brown's Interrupt List: EMM386 I/O dispatch table and handler calling
  convention (tables 02815 and 02816).
- [WCH CH36x driver](https://github.com/WCHSoftGroup/ch36x_linux): CH365 PCI IDs
  and BAR0 I/O space.
- PCI BIOS: `INT 1Ah AX=B101h/B102h` (presence/device lookup),
  `B10Ah` (read BAR0), `B109h/B10Ch` (read/write command register).
