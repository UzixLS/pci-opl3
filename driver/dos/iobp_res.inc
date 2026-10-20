; CPU Debug Extensions I/O backend. Original PCI-OPL3 implementation;
; the real-mode I/O-breakpoint approach was inspired by wbcbz7/TNDYBP.
.586p

IOBP_BLOCK_SIZE equ 6             ; source base, length, BAR0 offset (words)
IOBP_FRAME_DX equ 20              ; PUSH ES / PUSHAD / real-mode INT frame
IOBP_FRAME_AX equ 28
IOBP_FRAME_IP equ 34
IOBP_FRAME_CS equ 36

; Public aliases address the copy at backend_start, not this source image.
iobp_old_int1 equ $ - IOBP_RELOC
    dd 0
iobp_mask equ $ - IOBP_RELOC
    db 0                         ; assigned DR6 B0..B3 bits
iobp_blocks equ $ - IOBP_RELOC
    dw 4 * 3 dup (0)

; #DB arrives AFTER the original I/O. Only scalar byte IN AL,DX / OUT DX,AL
; are supported. All configured source ports are >= 100h, so immediate-port
; instructions cannot trigger one of our byte accesses. Looking at IP-1 is
; sufficient for these two opcodes, including harmless instruction prefixes.
;
; Use the interrupted stack, not global save slots: an NMI which performs
; monitored I/O can nest this handler. No BIOS/DOS calls, STI, or accesses to
; monitored ports occur here (BAR0 overlap is rejected; 61h is never trapped).
; Including the CPU frame and io_wait's return address, 42 stack bytes are
; needed per invocation. DS/FS/GS/SS and the upper halves of GPRs survive.
iobp_int1 equ $ - IOBP_RELOC
iobp_int1_image proc far
    cli
    push es
    pushad
    mov bp, sp
    mov edi, dr6
    movzx ecx, byte ptr cs:[iobp_mask]
    test edi, ecx
    jz iobp_chain

    ; Acknowledge our bits before doing I/O, so nested events cannot leave
    ; a stale hit behind. Keep foreign status bits, including single-step.
    mov eax, edi
    not ecx
    and eax, ecx
    mov dr6, eax

    mov es, word ptr [bp+IOBP_FRAME_CS]
    mov si, word ptr [bp+IOBP_FRAME_IP]
    dec si                       ; 16-bit wrap also handles return IP = 0000h
    movzx si, byte ptr es:[si]
    cmp si, 0ECh
    je short iobp_find
    cmp si, 0EEh
    jne iobp_chain                ; unsupported word/dword/string instruction
iobp_find:
    mov dx, word ptr [bp+IOBP_FRAME_DX]
    xor bx, bx
    mov ecx, 1
iobp_find_block:
    test edi, ecx
    jz short iobp_next_block
    mov ax, dx
    sub ax, word ptr cs:[iobp_blocks+bx]
    cmp ax, word ptr cs:[iobp_blocks+bx+2]
    jb short iobp_port_found
iobp_next_block:
    add bx, IOBP_BLOCK_SIZE
    shl ecx, 1
    test cl, byte ptr cs:[iobp_mask]
    jnz short iobp_find_block
    jmp short iobp_chain

iobp_port_found:
    cmp word ptr cs:[bar0], 0
    je short iobp_wait            ; /L: original I/O already happened
    add ax, word ptr cs:[iobp_blocks+bx+4]
    add ax, word ptr cs:[bar0]
    mov dx, ax
    cmp si, 0ECh
    je short iobp_input
    mov al, byte ptr [bp+IOBP_FRAME_AX]
    out dx, al
    jmp short iobp_wait
iobp_input:
    in al, dx
    mov byte ptr [bp+IOBP_FRAME_AX], al ; replace only AL in the saved EAX
iobp_wait:
    call io_wait + IOBP_RELOC
    movzx ecx, byte ptr cs:[iobp_mask]
    not ecx
    and edi, ecx
    test edi, 0E00Fh              ; foreign Bn, BD, BS, or BT also pending?
    jnz short iobp_chain
    popad
    pop es
    iret
iobp_chain:
    popad
    pop es
    jmp dword ptr cs:[iobp_old_int1]
iobp_int1_image endp

.386
