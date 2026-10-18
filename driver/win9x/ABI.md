# Win9x ABI

`abi.h` and `abi.inc` contain the VMM/CONFIGMG definitions used by the driver,
checked against the Windows Me DDK. The selected services and flags are
available in Windows 95. A DDK installation is not needed to build.

## Binary layout

`PCIOPL3_DDB` is the sole export, ordinal 1: an 80-byte Win40 DDB, SDK `0400h`,
device ID `0`, name `PCIOPL3 `, and a relocated control-procedure pointer.
The LE image is a dynamic VxD with no service table or V86/PM application API.

Code is in `_LTEXT` / `LCODE`; data, including registry names, is in `_LDATA` /
`LDATA`. Both objects are shared, preloaded, nondiscardable and locked. Their
flags are `2065h` and `2063h` (VXDLDR types 1 and 2). `RESIDENT` selects static
SCODE/SDATA instead; VXDLDR rejects a DDB in types 3 through 6. The driver has
no CRT, DLL imports, heap allocation or stack-checking helper.

`CMCONFIG` uses byte packing, size 216. I/O count, bases and lengths begin at
offsets 92, 94 and 134. Compile-time assertions check these values. CH365 has
one I/O BAR; other I/O range counts are rejected. MMIO and IRQs are unused.

## Services and callbacks

| Service | Device | Ordinal | Convention |
|---|---:|---:|---|
| Get_Sys_VM_Handle | `0001h` | `0003h` | VM handle in EBX |
| Begin_Critical_Section | `0001h` | `001Fh` | Flags in ECX |
| End_Critical_Section | `0001h` | `0020h` | Register service |
| Simulate_IO | `0001h` | `0094h` | Tail jump with trap registers |
| Install_IO_Handler | `0001h` | `0096h` | Port in EDX, handler in ESI, failure in CF |
| Remove_IO_Handler | `0001h` | `0116h` | Port in EDX, failure in CF |
| CONFIGMG_Register_Device_Driver | `0033h` | `000Eh` | cdecl, 4 arguments |
| CONFIGMG_Get_Alloc_Log_Conf | `0033h` | `003Bh` | cdecl, 3 arguments |
| CONFIGMG_Read_Registry_Value | `0033h` | `003Eh` | cdecl, 7 arguments |

Service calls encode `INT 20h` followed by the device/ordinal DWORD; ordinal
bit `8000h` selects a tail jump. CONFIGMG wrappers use tail jumps to preserve
the cdecl return address and arguments. Configuration callbacks take five
DWORD arguments.

I/O callbacks receive EAX=data, EBX=VM, ECX=type, EDX=port and EBP=client frame.
Types `0` and `4` are byte input/output; others go to `Simulate_IO` before
registers are changed. Byte input replaces only AL. C thunks clear DF on entry
and restore the incoming DF on return.

The control handler follows DDK `Control_Dispatch ..., cCall`: PnP returns
CONFIGRET in EAX with CF set, including `CR_SUCCESS=0`. Dynamic init/exit return
a boolean in EAX and success/failure through CF. Unknown control messages
succeed; unknown configuration functions return `CR_DEFAULT`.

`W32_DEVICEIOCONTROL` passes a 48-byte `DIOCParams` in ESI. Offsets 24/28/32
hold the output buffer, size and returned-byte-count pointer. Codes 0/-1
open/close the device; code 1 returns `OPL_STATUS` from `diag.h` (ABI version 1).
Errors return in EAX with CF clear. Status requests run under the critical
section and do not access hardware.

`PCILOAD` obtains the VXDLDR client API through INT 2Fh, AX=1684h/BX=27h.
AX=1 and DS:DX=filename load the image; AX=2, BX=0 and DS:DX=module name release
its own successful load. CF/AX carry the result. The probe does not send
`PNP_NEW_DEVNODE`.

## State and lifetime

Control, configuration and byte I/O handlers enter the nested VMM critical
section. It serializes resource changes and ownership while leaving hardware
IRQs enabled. The driver has no IRQ handler. DOS ownership prevents another
VM from interleaving address/data writes.

Hardware access starts after configuration and acquisition of all port
handlers. Failed acquisition removes handlers installed by this instance.
If removal fails, its bookkeeping bit stays set: inactive handlers return
`FFh` or discard output, and restart/unload fail until removal succeeds.
`CONFIG_REMOVE` skips hardware access; normal pre-remove/stop notifications
reset the chip while it is accessible.

Reset enables OPL3, disables four-operator pairing and rhythm, keys off all
18 channels, clears implemented operator/channel registers, resets timers
and returns to OPL2 mode. It skips unimplemented operator addresses and CH365
bridge-control registers.

## Loader audit

`tests/audit_loader.py` executes `PreScanObjects` from the Me DDK's VXDLDR,
intercepting `_HeapAllocate`. This checks object classification and allocation;
it does not execute a full load or a PnP sequence.

The input is `me_dbg.CAB` member `me_db170` (VXDLDR.VXD), SHA256:
`e111b99b4908c2b24a27af7bc2cec34e155749499dc8eb081a30cc31fd94268c`.
Symbols are in `me_db308` (VXDLDR.SYM). In object 5 (`PNP`), `PreScanObjects`
is at `06A0h`, `GetObjType` at `075Ah`, and `AllocateObjectMemory` at `0E5Eh`.
The object-type table is in object 7 at offset 5. For locked types 1/2,
allocation uses `_HeapAllocate(size, 0)` without `HeapSwappable`.
DDK binaries are supplied separately and are not included in the package.

## References

- [Microsoft Me DDK](https://archive.org/details/DDK-9x-ME): `WMEDDK.ZIP`,
  `WME-DDK.EXE`, `me_env.CAB`. Header members: `configmg.h/inc` = `me_en28/29`,
  `vmm.h/inc` = `me_en177/178`, `vwin32.h` = `me_en194`, `vxdldr.h` = `me_en196`.
- [Microsoft KB Q140731](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/140/731.HTM):
  PnP loading through `*CONFIGMG` and `DeviceDriver`.
- [Microsoft KB Q247251](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/247/251.HTM):
  registration flags and stop/reload behavior.
- [Virtual Device Adaptation Guide, chapter 20](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/):
  I/O callbacks and `Simulate_IO`. Its initialization-only handler restriction
  applies to Windows 3.0, not Windows 95 dynamic VxDs.
- [Open Watcom Linker Guide](https://open-watcom.github.io/open-watcom-v2-wikidocs/lguide.html):
  dynamic VxD format and segment attributes.
- [Enhancing WDEB386 with External Debugger Commands](https://techshelps.github.io/MSDN/TECHART/html/msdn_dynvxd.htm):
  dynamic init/exit results and Win32 DeviceIoControl dispatch.
