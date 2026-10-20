; VIA 686/A/B and 8231 FM-write trap. This code is original to PCI-OPL3;
; register definitions follow the VIA south-bridge data sheets.
; Only these data and the handler survive DOS AH=31h.
VIA_COUNTER_OFFSET equ 0FCh
VIA_COUNTER_POLLS equ 256

; Public aliases address the copy at backend_start, not this source image.
old_int2 equ $ - VIA_RELOC
    dd 0
via_trap_base equ $ - VIA_RELOC
    dw 0
via_counter_failed equ $ - VIA_RELOC
    db 0
via_saved_eax equ $ - VIA_RELOC
    dd 0
via_saved_esp equ $ - VIA_RELOC
    dd 0
via_saved_ss equ $ - VIA_RELOC
    dw 0

; NMI is blocked by the CPU until IRET. The handler does not call BIOS/DOS,
; enable interrupts or execute any intermediate IRET. Thus these save slots
; and this stack cannot be reentered by a hardware NMI. The interrupted
; stack only needs the CPU's six-byte real-mode interrupt frame.
align 2
via_stack db 128 dup (0)
via_stack_top equ $ - VIA_RELOC

; CH365's free-running byte counter advances every 128 PCI clocks (3.84 us
; at 33.3 MHz). A delta of TWO guarantees at least one complete tick despite
; the unknown initial phase: enough for YMF262's 32 master clocks (~2.23 us)
; even at CH365's maximum 40 MHz PCI clock (one tick = 3.2 us).
; Sample after the write, subtract modulo 256, and bound polling so a dead
; counter cannot lock up NMI. CF=1 on timeout. Preserves AX (including the
; pending data in AH) and BX; clobbers CX, DX and flags. Also used at install.
via_counter_wait equ $ - VIA_RELOC
via_counter_wait_image proc near
    push ax
    mov dx, word ptr cs:[bar0]
    add dx, VIA_COUNTER_OFFSET
    in al, dx
    mov ah, al
    mov cx, VIA_COUNTER_POLLS
via_counter_poll:
    in al, dx
    sub al, ah
    cmp al, 2
    jae short via_counter_ready
    loop via_counter_poll
    stc
    pop ax
    ret
via_counter_ready:
    clc
    pop ax
    ret
via_counter_wait_image endp

via_nmi equ $ - VIA_RELOC
via_nmi_image proc far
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
    jb via_nmi_chain
    cmp al, 2
    ja via_nmi_chain              ; 0 and 3 are not valid FM-write events

    movzx bx, al
    dec bx
    shl bx, 1                    ; bank 0 -> BAR0, bank 1 -> BAR0+2
    add bx, word ptr cs:[bar0]
    add dx, 2
    in al, dx                    ; latched register index, then latched data
    mov ah, al
    dec dx
    in al, dx
    cmp byte ptr cs:[via_counter_failed], 0
    jne short via_nmi_done       ; drain the latch, but stop unsafe writes
    xchg al, ah                  ; AL=index, AH=data; io_wait preserves AH
    mov dx, bx
    out dx, al
    call via_counter_wait_image  ; required even with /W:0: guest pause is lost
    jc short via_nmi_timer_failed
    call io_wait + VIA_RELOC
    mov al, ah
    mov dx, bx
    inc dx
    out dx, al
    call via_counter_wait_image  ; also protect the next register write
    jc short via_nmi_timer_failed
    call io_wait + VIA_RELOC
    jmp short via_nmi_done

via_nmi_timer_failed:
    mov byte ptr cs:[via_counter_failed], 1 ; remain stopped until reboot
via_nmi_done:
    pop edx
    pop ecx
    pop ebx
    ; Match VIAFMTSR's BX workaround for Duke Nukem 3D 1.3D on VIA.
    ; Apply only after successful FM forwarding; unrelated NMIs and
    ; counter failures preserve the original registers.
    cmp byte ptr cs:[via_counter_failed], 0
    jne short via_nmi_bx_done
    cmp bx, 0388h
    je short via_nmi_bx_adjust
    cmp bx, 0389h
    jne short via_nmi_bx_done
via_nmi_bx_adjust:
    mov bx, 0010h                ; preserve the high word of EBX
via_nmi_bx_done:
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
via_nmi_image endp
