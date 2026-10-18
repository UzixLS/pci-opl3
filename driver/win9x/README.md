# PCI-OPL3 for Windows 95/98/Me

Version 0.1. FM driver for DOS programs running inside Windows, using the
CH365-based PCI-OPL3 card (`PCI\VEN_4348&DEV_5049`). Supports one card and one
DOS session at a time. Digital Sound Blaster audio, DMA, MIDI and MPU-401 are
not implemented. For real DOS, use the separate DOS driver.

## Build

Run `build.bat` with Open Watcom installed at `C:\Dev\ow`, or set `WATCOM` to
its location. No DDK installation is required. The VxD has no CRT dependency.

Files in `dist`:

| File | Purpose |
|---|---|
| `PCIOPL3.VXD` | Dynamic VxD |
| `PCIOPL3.INF` | Plug and Play installation |
| `OPLTEST.EXE` | DOS timer and two-bank audio test |
| `PCISTAT.EXE` | Settings, PnP state, file checksums and SBEMUL diagnostics |
| `PCILOAD.EXE` | VXDLDR loading diagnostic |
| `SBEMUL.REG` | WDM Sound Blaster coexistence setting |
| `INSTALL.TXT` | Installation instructions |

`test.bat` rebuilds and runs the host tests. It requires Python 3; set `PYTHON`
if Python is not on `PATH`. Then run `python package.py` to create
`dist/PCIOPL3.ZIP` and `BUILD.TXT` with file checksums.

See [ABI.md](ABI.md) for the driver interface and [TESTING.md](TESTING.md) for
validation results and hardware checks.

## Installation

1. Copy `dist` to the target computer.
2. In New Hardware or Device Manager's **Update driver**, choose **Have Disk**
   and select `PCIOPL3.INF`.
3. Select **PCI-OPL3 DOS FM** and restart Windows. The device belongs under
   **Sound, video and game controllers**.
4. Run `OPLTEST /T` in a DOS window. Both timer tests should pass, followed by
   a bank 0 tone on the left and a bank 1 tone on the right.
5. Close that DOS window before starting a game in another session.

Install only on PCI-OPL3 hardware: other CH365 cards share the same PCI ID.
Windows assigns the PCI resources. No `SYSTEM.INI` entry or DOS TSR is needed.

To replace the VxD, close DOS sessions, disable the device, replace
`%windir%\SYSTEM\PCIOPL3.VXD`, then reboot and enable the device. To uninstall,
remove **PCI-OPL3 DOS FM** in Device Manager and restart.

## Settings

Use Regedit to edit `REG_DWORD` values in the device's software key:

```text
HKEY_LOCAL_MACHINE\System\CurrentControlSet\Services\Class\Media\NNNN
```

Find `NNNN` by `DriverDesc=PCI-OPL3 DOS FM` and `DeviceDriver=PCIOPL3.VXD`, or
use `PCISTAT` to print the path. A System-class installation uses
`Class\System\NNNN`. Settings take effect after disabling/enabling the device
or rebooting. Reinstalling the INF restores defaults.

| Value | Default | Accepted values |
|---|---:|---|
| `WaitCycles` | `1` | Decimal `0` through `255` |
| `SBBase` | `0` | `0`, hexadecimal `220`, or hexadecimal `240` |

`WaitCycles` adds reads of port `61h` after each redirected byte access.
Increase it if detection or writes are unreliable. Reset operations use minimum
delays even with `WaitCycles=0`.

| DOS port | CH365 port |
|---|---|
| `388h` | BAR0 + 0: bank 0 address/status |
| `389h` | BAR0 + 1: bank 0 data |
| `38Ah` | BAR0 + 2: bank 1 address |
| `38Bh` | BAR0 + 3: bank 1 data |

`SBBase` enables FM aliases at `base+0..3` and `base+8..9`; the latter pair maps
to bank 0. Missing settings use defaults. Invalid values, types or lengths
prevent startup.

## DOS sessions

The first DOS session accessing FM owns the card until that session closes.
Returning from a game to its DOS prompt keeps ownership. Other sessions read
`FFh` and their writes are ignored. The Windows system VM cannot claim the card.

The chip is reset at startup, when the owner closes, and on normal stop or
shutdown. After device restart or suspend/resume, restart the game: OPL state
is not saved. Programs must retain Windows VMM/DPMI control.

A port already owned by another driver prevents startup. PCI-OPL3 rolls back
its handlers and leaves the existing driver in place.

## Sound Blaster effects with WDM audio

`SBEMUL.SYS` also uses FM ports. A conflict can disable DOS Sound Blaster
effects while Windows audio continues to work. Keep `SBBase=0`, close DOS
sessions, import `SBEMUL.REG`, then reboot.

The file sets `SoftFM` (DWORD) to `1` under:

```text
HKEY_LOCAL_MACHINE\Software\Microsoft\Multimedia\WDMAudio\SBEmulator
```

Save any existing `SoftFM` value before importing. To undo, restore it or delete
only that value if it was absent, then reboot. The INF does not apply this
setting automatically.

[SBEMUL coexistence details](https://github.com/sdz-mods/VOPL3#3-sbemul-coexistence-softfm-and-sbpatchexe)
cover versions 4.10.2222 and 4.10.2223. Native VxD audio drivers require separate
configuration. Tested hardware is listed in [TESTING.md](TESTING.md).

## Diagnostics

Run from the package directory in a Windows DOS window:

```bat
PCISTAT /LOAD > PCISTAT.TXT
```

`PCISTAT` reports installed settings, VxD state, file CRC32, `SoftFM`, the
SBEMUL file version and `BLASTER`. SBEMUL file presence does not show whether
it is loaded. `/LOAD` attempts to load the installed VxD if needed; it does
not start the PCI device. If loading fails, run `PCILOAD > PCILOAD.TXT` for
the VXDLDR error. Field and error-code definitions are in [INSTALL.TXT](INSTALL.TXT).

`OPLTEST` checks hardware timers; `/T` also plays both banks. `/P:220` and
`/P:240` select enabled FM aliases. Use timer-only tests at `228h`/`248h`,
which expose only two ports. The utility tests the responding OPL device,
so check Device Manager and listen to both tones to verify the installation.
