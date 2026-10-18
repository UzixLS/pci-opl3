# Testing

Version 0.1. Host validation: 2026-10-18, Open Watcom 2.0beta1, change 39003.

## Host tests

Run `test.bat` on the Windows NT build host with Open Watcom and Python 3.
It rebuilds the binaries and runs:

| Check | Coverage | Result |
|---|---|---|
| Build | VxD, INF and diagnostic utilities | Pass |
| `test_core.exe` | Routing, delays, ownership, settings, resources, PnP and rollback | Pass |
| `test_thunks.exe` | Production ASM/C callbacks, registers, flags, stack and critical sections | Pass |
| `verify_vxd.py` | LE header, DDB, locked objects, relocations, services and imports | Pass |
| `test_image.py` | Rejection of static and pageable DDB objects | Pass |

The C tests mock Configuration Manager and I/O. The assembly tests execute
production objects at ring 3, intercepting `INT 20h` and `IN`/`OUT` through
vectored exceptions. They do not emulate Win9x or access the card.

The optional loader audit runs the DDK VXDLDR object pre-scan with heap
allocation stubbed:

```bat
python tests\audit_loader.py C:\path\to\me_db170
```

It accepts the release image with two locked allocations and rejects a static
DDB with loader error 6. Additional arguments are `image.vxd expected_error`
pairs. The required DDK binary is identified in [ABI.md](ABI.md).

## Hardware results

Results reported from the target computers:

| Configuration | Check | Result |
|---|---|---|
| Windows 98 SE, 4.10.2222 A | Driver loading and FM operation, System-class installation | Pass |
| Windows 98, VIA EPIA V / VT8231, VIA AC'97 WDM 6.14.01.3870s | FM and DOS Sound Blaster effects with `SoftFM=1`, `SBBase=0` | Pass |
| Windows 95 and Me | Hardware operation | Not tested |

The VIA test's SBEMUL version and game were not recorded. Media-class
installation and the additional SBEMUL fields in PCISTAT remain unverified
on the target.

## Hardware checklist

Run separately on Windows 95, 98/98 SE and Me. Record OS build, CPU/chipset,
card revision, BAR0 range, settings, other audio drivers and game versions.
The checks below have not been recorded individually.

- Install/update with the Media INF; check the device category and settings.
  Reboot and verify automatic startup.
- Disable/enable, remove/reinstall and shut down. Check for stale port handlers,
  stuck tones and protection faults. After suspend/resume, restart the game.
- Run `OPLTEST` and `OPLTEST /T` at `388h`. Check both timers and both outputs.
- Test `SBBase=220h` and `240h` at the base and base+8 aliases. Use `/T` only
  at the four-port base; `228h`/`248h` expose only the first pair.
- Run windowed, full-screen and Windows-DPMI DOS games, including sustained
  FM playback with digital effects from another driver.
- Start a second DOS session while the first owns the card. It must not alter
  the sound. Returning to the owner's prompt must retain ownership; closing
  or forcibly terminating it must silence the chip and release ownership.
- Check `WaitCycles=0/1/2/255`. Invalid setting values/types and occupied FM
  ports must prevent startup without leaving partial handlers.

Timer detection alone does not identify this driver. Check Device Manager and
both audio outputs. An emulator run cannot establish physical CH365 timing.
