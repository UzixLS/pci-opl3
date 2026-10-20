; Optional /IOBP:IVT backend. Keep the physical DOS IVT available to games
; which use INT 1 as a data pointer (Chip's Challenge's CC2.PAC does this).
; IDTR points here; #DB goes straight to iobp_int1. All other vectors fetch
; their CURRENT far pointer from physical 0000:0000, including DOS AH=25h
; changes and direct IVT writes made after installation.

IOBP_IVT_STUB_SIZE equ 7

align 2
iobp_ivt_table equ $ - IOBP_RELOC
    dd 256 dup (0)

; Each stub saves BX and passes its physical IVT offset. Force a near jump
; so every stub has the same size, including the last few.
iobp_ivt_stubs equ $ - IOBP_RELOC
iobp_ivt_vector = 0
rept 256
    push bx
    mov bx, iobp_ivt_vector * 4
    jmp near ptr iobp_ivt_dispatch
    iobp_ivt_vector = iobp_ivt_vector + 1
endm

; Entry stack: saved BX, original IP, CS, FLAGS. Replace saved DS:BX with
; the destination far pointer, then RETF to it with the original CPU frame.
; Preserve ALL registers and live flags, including the upper halves of GPRs.
; No global scratch slots, STI, or IRET: nested NMIs remain safe and NMI
; blocking is left to the destination handler. Peak stack use is 16 bytes
; including the six-byte CPU frame; none remains when the handler starts.
iobp_ivt_dispatch proc near
    push ds
    push eax
    push bp
    mov bp, sp
    mov ax, 0                    ; MOV, not XOR: preserve live flags
    mov ds, ax
    mov eax, dword ptr [bx]
    mov bx, word ptr [bp+8]
    mov ds, word ptr [bp+6]
    mov dword ptr [bp+6], eax
    pop bp
    pop eax
    retf
iobp_ivt_dispatch endp
