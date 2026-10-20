# PCI-OPL3 for Windows 95/98/Me

FM driver for DOS programs running inside Windows, using the CH365-based
PCI-OPL3 card. Supports one card and one DOS session at a time.
Sound Blaster digital audio and MIDI/MPU-401 are not supported.
For real DOS, use the [DOS driver](../dos/README.md).


## Installation

1. Copy `dist` to the target computer.
2. In New Hardware or Device Manager's **Update driver**, choose **Have Disk**
   and select `PCIOPL3.INF`.
3. Select **PCI-OPL3 DOS FM** and restart Windows. The device belongs under
   **Sound, video and game controllers**.
4. Run `OPLTEST /T` in a DOS window. Both timer tests should pass, followed by
   a bank 0 tone on the left and a bank 1 tone on the right.
5. Close that DOS window before starting a game in another session.

Install only on PCI-OPL3 hardware: other CH365 cards share PCI ID `4348:5049`.
Windows assigns the PCI resources. No `SYSTEM.INI` entry or DOS TSR is needed.

Select AdLib or OPL3 music in the game. Sound effects require a separate
sound card and driver.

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

`WaitCycles` adds delay after each FM access. Increase it if detection or
writes are unreliable.

The default FM ports are `388h`-`38Bh`. `SBBase=220h` also enables
`220h`-`223h` and `228h`-`229h`; `SBBase=240h` enables `240h`-`243h` and
`248h`-`249h`. The two-port aliases access bank 0 only.
Invalid registry settings prevent startup.

## DOS sessions

The first DOS session accessing FM owns the card until that session closes.
Returning from a game to its DOS prompt keeps ownership. Close that DOS
window before starting another game.

After device restart or suspend/resume, restart the game: OPL state is not
saved. DOS extenders that take control away from Windows VMM/DPMI are
unsupported.

A conflict with another driver using the same FM ports prevents startup.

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
configuration.

## Diagnostics

Run from the package directory in a Windows DOS window:

```bat
PCISTAT /LOAD > PCISTAT.TXT
```

`PCISTAT` reports driver settings, device state and Sound Blaster
configuration. `/LOAD` attempts to load the installed VxD if needed; it does
not start the PCI device. If loading fails, run `PCILOAD > PCILOAD.TXT`.
Field and error-code definitions are in [INSTALL.TXT](INSTALL.TXT).

`OPLTEST` checks hardware timers; `/T` also plays both banks. `/P:220` and
`/P:240` select enabled FM aliases. Use timer-only tests at `228h`/`248h`,
which expose only two ports. The utility tests the responding OPL device,
so check Device Manager and listen to both tones to verify the installation.

## Build

Run `build.bat` with Open Watcom installed at `C:\Dev\ow`, or set `WATCOM` to
its location. No DDK installation is required. Output files are in `dist`.

Run `test.bat` to build and test; it also requires Python 3. Set `PYTHON`
if Python is not on `PATH`. Run `python package.py` to create
`dist/PCIOPL3.ZIP`.

Developer documentation: [driver interface](ABI.md).
