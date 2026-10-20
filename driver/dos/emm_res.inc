; Microsoft EMM386 resident I/O backend, kept in place at backend_start.
; Uses the shared bar0 and io_wait; populated by install_emm.
emm_io_table:
    dw MAX_PORTS * 2 dup (0)

; Microsoft EMM386 calls this routine in ring 0 with 32-bit registers.
; ECX is zero for input and nonzero (4 or 8, depending on EMM386) for output.
emm_io_handler proc far
    push ebx
    push ecx
    push edx

    cmp word ptr cs:[bar0], 0
    je short port_ready
    xor bx, bx
find_mapped_port:
    cmp dx, word ptr cs:[emm_io_table+bx]
    je short mapped_port
    add bx, 4
    jmp short find_mapped_port
mapped_port:
    shr bx, 2                     ; dispatch table index = BAR0 offset
    mov dx, word ptr cs:[bar0]
    add dx, bx
port_ready:
    test ecx, ecx
    jz short handle_input

    push eax
    out dx, al
    call io_wait
    pop eax
    jmp short handler_done

handle_input:
    in al, dx
    mov bl, al
    call io_wait
    mov al, bl

handler_done:
    pop edx
    pop ecx
    pop ebx
    clc
    retf
emm_io_handler endp

