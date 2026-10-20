# PCI-OPL3 DOS driver

`PCIOPL3.COM` redirects AdLib/OPL3 ports `388h`-`38Bh` to a CH365-based
PCI-OPL3 card. It provides FM music, not Sound Blaster digital audio.
For DOS programs running inside Windows 95/98/Me, use the
[Windows driver](../win9x/README.md).

## Requirements

- Intel 486 or newer.
- Real DOS with Microsoft EMM386 v4.46 or newer for the default mode.
- PCI BIOS and a PCI-OPL3 card with a BIOS-assigned I/O address.

Two alternative modes are available:

| Mode | Requirements | Limitations |
| --- | --- | --- |
| `/VIA` | VIA VT82C686, VT82C686A, VT82C686B or VT8231 south bridge; onboard audio enabled in BIOS | Forwards FM writes only; reads come from south bridge, not the OPL3 chip |
| `/IOBP` | CPU Debug Extensions (normally Pentium/AMD K5 or newer); DOS without EMM386, QEMM or Windows | Real-mode programs only; cannot coexist with debuggers or other hardware-breakpoint users |

## Installation

Load EMM386 in `CONFIG.SYS`, for example:

```text
DEVICE=C:\DOS\HIMEM.SYS
DEVICE=C:\DOS\EMM386.EXE NOEMS
```

Then run the driver from `AUTOEXEC.BAT` or the command prompt before
starting a game:

```text
PCIOPL3
```

Select AdLib or OPL3 music in the game. Sound effects require a separate
sound card and driver.

The driver stays resident. Reboot to remove it, change its settings or
switch modes. Running it again does not update the installed instance.

## Options

```text
PCIOPL3 [/EMM] [/L | /D:n] [/W:n] [/ADL] [/SB:220|240|260|280] [/P:hhhh ...]
PCIOPL3 /VIA [/D:n] [/W:n]
PCIOPL3 /IOBP[:IVT] [/L | /D:n] [/W:n] [/ADL] [/SB:220|240|260|280] [/P:hhhh ...]
```

| Option | Purpose |
| --- | --- |
| `/EMM` | Use EMM386; this is the default |
| `/VIA` | Use the VIA hardware FM trap |
| `/IOBP` | Use CPU I/O breakpoints |
| `/IOBP:IVT` | Use I/O breakpoints with a private interrupt table; supports games that overwrite the DOS INT 1 vector |
| `/D:n` | Select CH365 device 0-255 in PCI BIOS order |
| `/W:n` | Add 0-255 wait cycles after each OPL access; default 1 |
| `/L` | Add wait cycles at the original ports without redirecting to PCI |
| `/P:hhhh` | Set one hexadecimal source port; repeat for up to 16 ports |
| `/ADL` | Port alias: `/P:388 /P:389 /P:38A /P:38B` |
| `/SB:2x0` | Port alias: `/P:2x0 /P:2x1 /P:2x2 /P:2x3 /P:2x8 /P:2x9` |

Choose only one of `/EMM`, `/VIA` and `/IOBP`. `/L` cannot be combined
with `/D`; `/VIA` cannot be combined with `/L` or any port options.

If more than one CH365 is present, select the PCI-OPL3 card explicitly.
For example, to select the second CH365:

```text
PCIOPL3 /D:1
```

Start with the default wait count. Increase it if AdLib detection or
register writes are unreliable:

```text
PCIOPL3 /W:2
```

For an existing card at legacy OPL ports that only needs extra delays:

```text
PCIOPL3 /L /W:2
```

This mode does not require a CH365 or PCI BIOS.

### Custom ports

`/P`, `/ADL` and `/SB` replace the default port list. They may be combined;
aliases expand in place to the `/P` sequences above, and duplicates are
ignored. The combined list can contain at most 16 unique ports. Each `/P`
port must be between `0100h` and `FFFFh`; `/SB` accepts bases `220h`, `240h`, `260h` and `280h`.
The `/SB` aliases select FM ports only, excluding mixer and DSP ports.

In PCI mode, ports map to consecutive card offsets in command-line order.
For example:

```text
PCIOPL3 /P:220 /P:221 /P:222 /P:223
```

This redirects `220h-223h` to the card's two OPL3 address/data pairs
instead of `388h-38Bh`. With `/L`, each port keeps its original address.

For `/IOBP`, the port list must fit in four hardware breakpoints. Consecutive
ports can share a breakpoint in aligned groups of two or four; the default
`388h-38Bh` uses one. Keep ports in ascending order where possible.
Reordering ports also changes their destination offsets. Source ports must
not overlap the CH365's 256-byte I/O range.

## VIA mode

On supported chipsets, VIA mode offers the best compatibility of the three
modes with real-mode and protected-mode DOS programs, including Doom and
Duke Nukem 3D.

Enable onboard audio in the BIOS, boot DOS and run:

```text
PCIOPL3 /VIA
```

Only the south bridges listed above are supported. The onboard audio
function must have a BIOS-assigned I/O address. Do not load another VIA
audio/FM driver or configure another card to decode `388h-38Bh`.

`/W:n` adds extra delay; the required OPL3 write delay remains active even
with `/W:0`. Increasing `/W` cannot fix games that need direct OPL3
timer/status reads, since this mode forwards writes only.

## CPU I/O-breakpoint mode

Boot DOS without a memory manager or debugger, then run:

```text
PCIOPL3 /IOBP
```

This mode supports ordinary byte `IN AL,DX` and `OUT DX,AL` instructions
only, not word, dword or string I/O. Other hardware at the source ports still
receives the original accesses.

For games that overwrite INT 1, such as DOS Chip's Challenge, reboot and use:

```text
PCIOPL3 /IOBP:IVT
```

This variant keeps I/O breakpoints working through a private interrupt table.
Resident driver size is ~3.5 KB versus ~0.5 KB for ordinary `/IOBP`, with
a small overhead when handling other interrupts.

Both variants support real-mode programs only. DOS extenders or software
that changes CPU exception settings may crash the game. Reboot before
starting a debugger or loading a memory manager.
`/IOBP` `/L` is available for adding delays without PCI redirection.

## Troubleshooting

- **EMM386 required:** check that Microsoft EMM386 v4.46 or newer is loaded.
  MS-DOS 6.2 and later include a suitable version.
- **Card not found or invalid I/O address:** check the card and BIOS PCI
  resource assignment. Use `/D:n` if several CH365 devices are present.
- **Already installed:** reboot before changing settings or modes.
- **Music detection fails:** try a larger `/W` value. In `/VIA` mode,
  games that depend on OPL timer/status reads may remain incompatible.
- **A protected-mode game fails:** the default mode requires the game to
  retain EMM386/VCPI control. `/VIA` requires NMI delivery to DOS; `/IOBP`
  does not support DOS extenders.
- **The driver requests a reboot after a failed installation:** reboot
  before retrying or loading another driver.

All modes require byte I/O. EMM386 has a known problem with 32-bit I/O on
trapped ports.

## Build

Install Open Watcom at `C:\Dev\ow` (or edit the path in `build.bat`), then
run `build.bat` from this directory. The result is `PCIOPL3.COM`.
