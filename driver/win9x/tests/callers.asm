.386p
.model flat
extrn control:near, io_trap:near
extrn captured:byte
.code

capture macro
    mov dword ptr [captured+0], eax
    mov dword ptr [captured+4], ebx
    mov dword ptr [captured+8], ecx
    mov dword ptr [captured+12], edx
    mov dword ptr [captured+16], esi
    mov dword ptr [captured+20], edi
    mov dword ptr [captured+24], ebp
    pushfd
    pop eax
    mov dword ptr [captured+28], eax
endm

public _call_control
_call_control proc near
    pushfd
    pushad
    mov eax, [esp+40]
    mov ebx, [esp+44]
    mov edx, [esp+48]
    mov ecx, 11223344h
    mov esi, 55667788h
    mov edi, 99aabbcch
    mov ebp, 12345678h
    std
    call control
    capture
    popad
    popfd
    ret
_call_control endp

public _call_io
_call_io proc near
    pushfd
    pushad
    mov ebx, [esp+40]
    mov ecx, [esp+44]
    mov edx, [esp+48]
    mov eax, [esp+52]
    mov esi, 55667788h
    mov edi, 99aabbcch
    mov ebp, 12345678h
    std
    call io_trap
    capture
    popad
    popfd
    ret
_call_io endp

public _call_ioctl
_call_ioctl proc near
    pushfd
    pushad
    mov esi, [esp+40]
    mov eax, 23h
    std
    call control
    capture
    popad
    popfd
    ret
_call_ioctl endp
end
