; VIA 686/A/B and 8231 FM-write trap. This code is original to PCI-OPL3;
; register definitions follow the VIA south-bridge data sheets.
; Only these data and the handler survive DOS AH=31h.
old_int2 dd 0
via_trap_base dw 0
via_saved_eax dd 0
via_saved_esp dd 0
via_saved_ss dw 0

; NMI is blocked by the CPU until IRET. The handler does not call BIOS/DOS,
; enable interrupts or execute any intermediate IRET. Thus these save slots
; and this stack cannot be reentered by a hardware NMI. The interrupted
; stack only needs the CPU's six-byte real-mode interrupt frame.
align 2
via_stack db 128 dup (0)
via_stack_top label byte

via_nmi proc far
    cli
    mov dword ptr cs:[via_saved_eax], eax
    mov dword ptr cs:[via_saved_esp], esp
    mov word ptr cs:[via_saved_ss], ss
    mov ax, cs
    mov ss, ax
    mov esp, offset via_stack_top
    push ebx
    push ecx
    push edx

    mov dx, word ptr cs:[via_trap_base]
    in al, dx
    and al, 3
    cmp al, 1
    jb short via_nmi_chain
    cmp al, 2
    ja short via_nmi_chain        ; 0 and 3 are not valid FM-write events

    movzx bx, al
    dec bx
    shl bx, 1                    ; bank 0 -> BAR0, bank 1 -> BAR0+2
    add bx, word ptr cs:[bar0]
    add dx, 2
    in al, dx                    ; latched register index, then latched data
    mov ah, al
    dec dx
    in al, dx
    xchg al, ah                  ; AL=index, AH=data; io_wait preserves AH
    mov dx, bx
    out dx, al
    call io_wait
    mov al, ah
    mov dx, bx
    inc dx
    out dx, al
    call io_wait

    pop edx
    pop ecx
    pop ebx
    mov eax, dword ptr cs:[via_saved_esp]
    mov ss, word ptr cs:[via_saved_ss]
    mov esp, eax
    mov eax, dword ptr cs:[via_saved_eax]
    iret                         ; no PIC EOI: this is an NMI

via_nmi_chain:
    pop edx
    pop ecx
    pop ebx
    mov eax, dword ptr cs:[via_saved_esp]
    mov ss, word ptr cs:[via_saved_ss]
    mov esp, eax
    mov eax, dword ptr cs:[via_saved_eax]
    jmp dword ptr cs:[old_int2]   ; leave unrelated NMIs to the previous owner
via_nmi endp
