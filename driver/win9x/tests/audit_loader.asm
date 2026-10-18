.386p
.model flat
extrn audit_entry:dword
.code
public _audit_prescan
_audit_prescan proc near
    pushfd
    pushad
    mov ebp, [esp+40]
    cld
    call dword ptr [audit_entry]
    pushfd
    pop eax
    and eax, 1
    mov [esp+28], eax
    popad
    popfd
    ret
_audit_prescan endp
end
