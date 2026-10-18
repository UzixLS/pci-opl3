.386p
.model flat
include abi.inc

extrn _opl_init:near, _opl_exit:near, _opl_new_node:near
extrn _opl_config:near, _opl_io:near, _opl_vm_end:near, _opl_shutdown:near
extrn _opl_ioctl:near

_LDATA segment dword public use32 'LDATA'
public PCIOPL3_DDB
PCIOPL3_DDB label byte
    dd 0                        ; Next
    dw 0400h, 0                 ; Win95 SDK, unassigned device ID
    db 0, 1                     ; Driver version 0.1
    dw 0                        ; Loader-owned flags
    db 'PCIOPL3 '
    dd 80000000h                ; UNDEFINED_INIT_ORDER
    dd offset control
    dd 0, 0, 0, 0, 0            ; V86/PM APIs, CS:IP fields, reference
    dd 0, 0, 0                  ; Service table, count, Win32 services
    dd 50726576h                ; 'Prev' DDK sentinel
    dd 80                       ; Win40 DDB size
    dd 52737631h, 52737632h, 52737633h
_LDATA ends

_LTEXT segment dword public use32 'LCODE'
assume cs:flat, ds:flat, es:flat, ss:flat
public control, vxd_code_begin, vxd_code_end
vxd_code_begin label byte

control proc near
    pushfd
    cld
    pushad
    call _platform_enter
    mov eax, [esp+28]
    cmp eax, SYS_DYNAMIC_DEVICE_INIT
    je ctl_init
    cmp eax, SYS_DYNAMIC_DEVICE_EXIT
    je ctl_exit
    cmp eax, PNP_NEW_DEVNODE
    je ctl_pnp
    cmp eax, W32_DEVICEIOCONTROL
    je ctl_ioctl
    cmp eax, VM_TERMINATE
    je ctl_vm_end
    cmp eax, DESTROY_VM
    je ctl_vm_end
    cmp eax, SYSTEM_EXIT
    je ctl_shutdown
ctl_success:
    and dword ptr [esp+32], 0fffffffeh
    jmp short ctl_done
ctl_init:
    call _opl_init
    jmp short ctl_bool
ctl_exit:
    call _opl_exit
ctl_bool:
    mov [esp+28], eax           ; Dynamic init/exit boolean result.
    test eax, eax
    jnz short ctl_success
    or dword ptr [esp+32], 1
    jmp short ctl_done
ctl_pnp:
    push dword ptr [esp+20]      ; Saved EDX: load type
    push dword ptr [esp+20]      ; Saved EBX: devnode (stack moved by 4)
    call _opl_new_node
    add esp, 8
    mov [esp+28], eax
    ; DDK cCall convention: CF=1, EAX=CONFIGRET (including CR_SUCCESS=0).
    or dword ptr [esp+32], 1
    jmp short ctl_done
ctl_ioctl:
    push dword ptr [esp+4]       ; Saved ESI: DIOCParams
    call _opl_ioctl
    add esp, 4
    mov [esp+28], eax
    jmp ctl_success
ctl_vm_end:
    push dword ptr [esp+16]      ; Saved EBX: VM handle
    call _opl_vm_end
    add esp, 4
    jmp short ctl_success
ctl_shutdown:
    call _opl_shutdown
    jmp short ctl_success
ctl_done:
    call _platform_leave
    popad
    popfd
    ret
control endp

; VMM delivers EAX=data, EBX=VM, ECX=type, EDX=port, EBP=client frame.
; Leave every register untouched for Simulate_IO's recursive dispatch.
public io_trap
io_trap proc near
    cmp ecx, 4
    jbe short io_byte
    vxdjmp VMM_Simulate_IO
io_byte:
    pushfd
    cld
    pushad
    call _platform_enter
    push dword ptr [esp+28]      ; data
    push dword ptr [esp+24]      ; port
    push dword ptr [esp+32]      ; type
    push dword ptr [esp+28]      ; VM
    call _opl_io
    add esp, 16
    mov [esp+28], eax
    call _platform_leave
    popad
    popfd
    ret
io_trap endp

; cdecl callback; preserve DF and all registers except EAX.
public _config_thunk
_config_thunk proc near
    pushfd
    cld
    pushad
    call _platform_enter
    ; Original fifth argument is now at ESP+56. Repeated pushes keep this
    ; displacement constant while copying arguments right-to-left.
    push dword ptr [esp+56]
    push dword ptr [esp+56]
    push dword ptr [esp+56]
    push dword ptr [esp+56]
    push dword ptr [esp+56]
    call _opl_config
    add esp, 20
    mov [esp+28], eax
    call _platform_leave
    popad
    popfd
    ret
_config_thunk endp

; Tail jumps preserve the CONFIGMG cdecl stack frame.
public _cm_register, _cm_get_config, _cm_read_value
_cm_register proc near
    vxdjmp CM_Register_Device_Driver
_cm_register endp
_cm_get_config proc near
    vxdjmp CM_Get_Alloc_Log_Conf
_cm_get_config endp
_cm_read_value proc near
    vxdjmp CM_Read_Registry_Value
_cm_read_value endp

public _platform_system_vm, _platform_enter, _platform_leave
_platform_system_vm proc near
    push ebx
    vxdcall VMM_Get_Sys_VM_Handle
    mov eax, ebx
    pop ebx
    ret
_platform_system_vm endp
_platform_enter proc near
    pushad
    xor ecx, ecx                ; Nested VMM critical section, IRQs unchanged
    vxdcall VMM_Begin_Critical_Section
    popad
    ret
_platform_enter endp
_platform_leave proc near
    pushad
    vxdcall VMM_End_Critical_Section
    popad
    ret
_platform_leave endp

public _platform_hook, _platform_unhook
_platform_hook proc near
    push esi
    mov edx, [esp+8]
    mov esi, offset io_trap
    vxdcall VMM_Install_IO_Handler
    sbb eax, eax
    inc eax
    pop esi
    ret
_platform_hook endp
_platform_unhook proc near
    mov edx, [esp+4]
    vxdcall VMM_Remove_IO_Handler
    sbb eax, eax
    inc eax
    ret
_platform_unhook endp

public _platform_in, _platform_out
_platform_in proc near
    mov edx, [esp+4]
    xor eax, eax
    in al, dx
    ret
_platform_in endp
_platform_out proc near
    mov edx, [esp+4]
    mov eax, [esp+8]
    out dx, al
    ret
_platform_out endp
vxd_code_end label byte
_LTEXT ends
end
