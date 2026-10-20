; Debug Extensions detection, ordered block packing, installation and rollback.
; All state here is discarded after installation; handlers use iobp_blocks.
.586p

iobp_count db 0
iobp_ivt_mode db 0
iobp_saved_idtr dw 0
    dd 0
iobp_private_idtr dw 03FFh
    dd 0
iobp_read_idtr dw 0
    dd 0
iobp_gd_busy db 0
iobp_control dd 0
iobp_saved_cr4 dd 0
iobp_saved_dr0 dd 0
iobp_saved_dr1 dd 0
iobp_saved_dr2 dd 0
iobp_saved_dr3 dd 0
iobp_saved_dr6 dd 0
iobp_saved_dr7 dd 0
iobp_global_bits db 02h, 0Ah, 2Ah, 0AAh

msg_iobp_real db 'Error: /IOBP requires real mode. Boot DOS without EMM386/QEMM/Windows.',13,10,'$'
msg_iobp_cpu db 'Error: /IOBP requires CPU Debug Extensions (CPUID DE).',13,10,'$'
msg_iobp_busy db 'Error: debug registers are in use; remove the debugger or other I/O-breakpoint TSR.',13,10,'$'
msg_iobp_blocks db 'Error: selected ports require $'
msg_iobp_limit db ' I/O breakpoints; available: 4. /P order is preserved.',13,10,'$'
msg_iobp_overlap db 'Error: /IOBP source ports overlap the CH365 BAR0 window.',13,10,'$'
msg_iobp_idtr db 'Error: /IOBP requires the standard DOS interrupt table at address 0.',13,10,'$'
msg_iobp_failed db 'Error: I/O breakpoint setup failed; original CPU settings restored.',13,10,'$'
msg_iobp_unsafe db 'Error: could not restore CPU settings. Interrupt handlers kept resident.',13,10
                db 'Reboot before running any sound software.',13,10,'$'
msg_iobp_ok db 'CPU I/O breakpoint mode; blocks: $'
msg_iobp_ivt_ok db 'Private interrupt table; DOS vectors remain available to the game.',13,10,'$'

; Return CF=1 without executing CPUID or touching CR4 on older CPUs.
iobp_check_cpu proc near
    pushfd
    pop ecx
    mov eax, ecx
    xor eax, 00200000h
    push eax
    popfd
    pushfd
    pop eax
    push ecx
    popfd
    xor eax, ecx
    test eax, 00200000h
    jz short iobp_no_cpu
    xor eax, eax
    cpuid
    cmp eax, 1
    jb short iobp_no_cpu
    mov eax, 1
    cpuid
    test dl, 4
    jz short iobp_no_cpu
    clc
    ret
iobp_no_cpu:
    stc
    ret
iobp_check_cpu endp

; Consume the deduplicated common list in command-line order, without sorting.
; Greedily take 4, 2, or 1 consecutive ports at the required alignment. Count
; ALL blocks for diagnostics, but never write beyond the four resident slots.
iobp_pack_ports proc near
    mov si, offset port_list
    mov di, offset iobp_blocks
    movzx cx, byte ptr [port_count]
    xor dx, dx                   ; original list index = destination offset
iobp_pack_next:
    mov ax, word ptr [si]
    mov bx, 1
    test al, 1
    jnz short iobp_pack_block
    cmp cx, 2
    jb short iobp_pack_block
    mov bp, ax
    inc bp
    cmp bp, word ptr [si+2]
    jne short iobp_pack_block
    mov bx, 2
    test al, 3
    jnz short iobp_pack_block
    cmp cx, 4
    jb short iobp_pack_block
    inc bp
    cmp bp, word ptr [si+4]
    jne short iobp_pack_block
    inc bp
    cmp bp, word ptr [si+6]
    jne short iobp_pack_block
    mov bx, 4
iobp_pack_block:
    cmp byte ptr [iobp_count], 4
    jae short iobp_count_block
    mov word ptr [di], ax
    mov word ptr [di+2], bx
    mov word ptr [di+4], dx
    add di, IOBP_BLOCK_SIZE
iobp_count_block:
    inc byte ptr [iobp_count]
    sub cx, bx
    add dx, bx
    shl bx, 1
    add si, bx
    test cx, cx
    jnz short iobp_pack_next
    cmp byte ptr [iobp_count], 4
    ja short iobp_pack_full

    mov cl, byte ptr [iobp_count]
    mov al, 1
    shl al, cl
    dec al
    mov byte ptr [iobp_mask], al
    ; R/W=10b; LEN=00b/01b/11b for 1/2/4 bytes. Global enables only.
    xor edx, edx
    mov bx, offset iobp_blocks
    mov ch, cl
    mov cl, 16
iobp_control_next:
    movzx eax, word ptr [bx+2]
    dec ax
    shl eax, 2
    or al, 2
    shl eax, cl
    or edx, eax
    add bx, IOBP_BLOCK_SIZE
    add cl, 4
    dec ch
    jnz short iobp_control_next
    movzx bx, byte ptr [iobp_count]
    dec bx
    mov dl, byte ptr [iobp_global_bits+bx]
    or edx, 0700h                ; fixed bit 10, compatibility LE/GE bits
    mov dword ptr [iobp_control], edx
    clc
    ret
iobp_pack_full:
    stc
    ret
iobp_pack_ports endp

; DX = handler offset. Call with interrupts disabled. The aligned dword
; replacement is atomic even with respect to an NMI performing monitored I/O.
iobp_hook_int1 proc near
    push es
    xor ax, ax
    mov es, ax
    mov eax, dword ptr es:[4]
    mov dword ptr [iobp_old_int1], eax
    xor eax, eax
    mov ax, cs
    shl eax, 16
    mov ax, dx
    mov dword ptr es:[4], eax
    pop es
    ret
iobp_hook_int1 endp

iobp_unhook_int1 proc near
    push es
    xor ax, ax
    mov es, ax
    mov eax, dword ptr [iobp_old_int1]
    mov dword ptr es:[4], eax
    pop es
    ret
iobp_unhook_int1 endp

; Reading DR7 itself faults if another owner set GD. Guard just that one MOV,
; acknowledge its BD event, restore GD, and skip the faulting instruction.
; Every other debug event is left to the previous handler. No DR access may
; follow restoring GD on this path, including in the caller's failure path.
iobp_probe_int1 proc far
    push ebp
    push eax
    mov bp, sp
    mov ax, cs
    cmp word ptr [bp+10], ax
    jne short iobp_probe_chain
    cmp word ptr [bp+8], offset iobp_probe_mov
    jne short iobp_probe_chain
    mov eax, dr6
    test eax, 2000h
    jz short iobp_probe_chain
    mov byte ptr cs:[iobp_gd_busy], 1
    and eax, 0FFFFDFFFh
    mov dr6, eax
    mov eax, dr7
    or eax, 2000h
    mov dr7, eax
    add word ptr [bp+8], 3        ; MOV EAX,DR7 is 0F 21 F8
    pop eax
    pop ebp
    iret
iobp_probe_chain:
    pop eax
    pop ebp
    jmp dword ptr cs:[iobp_old_int1]
iobp_probe_int1 endp

iobp_save_cpu proc near
    pushf
    cli
    mov dx, offset iobp_probe_int1
    call iobp_hook_int1
iobp_probe_mov:
    mov eax, dr7
    mov dword ptr [iobp_saved_dr7], eax
    call iobp_unhook_int1
    popf
    cmp byte ptr [iobp_gd_busy], 0
    jne short iobp_cpu_busy
    test dword ptr [iobp_saved_dr7], 020FFh
    jnz short iobp_cpu_busy       ; any L/G enable or GD means another owner
    mov eax, cr4
    mov dword ptr [iobp_saved_cr4], eax
    mov eax, dr0
    mov dword ptr [iobp_saved_dr0], eax
    mov eax, dr1
    mov dword ptr [iobp_saved_dr1], eax
    mov eax, dr2
    mov dword ptr [iobp_saved_dr2], eax
    mov eax, dr3
    mov dword ptr [iobp_saved_dr3], eax
    mov eax, dr6
    mov dword ptr [iobp_saved_dr6], eax
    clc
    ret
iobp_cpu_busy:
    stc
    ret
iobp_save_cpu endp

; Restore enables first. If they cannot be disabled, leave the live handler
; and all its routing intact. The caller must keep the TSR resident.
iobp_restore_cpu proc near
    mov eax, dword ptr [iobp_saved_dr7]
    mov dr7, eax
    mov eax, dr7
    test al, 0FFh
    jnz short iobp_restore_failed
    mov eax, dword ptr [iobp_saved_dr0]
    mov dr0, eax
    mov eax, dword ptr [iobp_saved_dr1]
    mov dr1, eax
    mov eax, dword ptr [iobp_saved_dr2]
    mov dr2, eax
    mov eax, dword ptr [iobp_saved_dr3]
    mov dr3, eax
    mov eax, dword ptr [iobp_saved_dr6]
    mov dr6, eax
    mov eax, dword ptr [iobp_saved_cr4]
    mov cr4, eax
    clc
    ret
iobp_restore_failed:
    stc
    ret
iobp_restore_cpu endp

; Build the private IDT before changing IDTR. The physical IVT is never
; modified by this mode after the temporary GD probe has been removed.
iobp_prepare_ivt proc near
    xor eax, eax
    mov ax, cs
    shl eax, 4
    add eax, offset iobp_ivt_table
    mov dword ptr [iobp_private_idtr+2], eax
    mov bx, offset iobp_ivt_table
    mov ax, offset iobp_ivt_stubs
    mov dx, cs
    mov cx, 256
iobp_fill_ivt:
    mov word ptr [bx], ax
    mov word ptr [bx+2], dx
    add ax, IOBP_IVT_STUB_SIZE
    add bx, 4
    loop iobp_fill_ivt
    mov word ptr [iobp_ivt_table+4], offset iobp_int1
    ; Foreign #DB events use the game's current INT 1, just like other
    ; interrupts. This does not permit coexistence with a DR-register owner.
    mov word ptr [iobp_old_int1], offset iobp_ivt_stubs + IOBP_IVT_STUB_SIZE
    mov word ptr [iobp_old_int1+2], dx
    ret
iobp_prepare_ivt endp

; SI -> expected six-byte IDTR. CF reports failed readback.
iobp_verify_idtr proc near
    sidt fword ptr [iobp_read_idtr]
    mov ax, word ptr [si]
    cmp ax, word ptr [iobp_read_idtr]
    jne short iobp_idtr_mismatch
    mov eax, dword ptr [si+2]
    cmp eax, dword ptr [iobp_read_idtr+2]
    jne short iobp_idtr_mismatch
    clc
    ret
iobp_idtr_mismatch:
    stc
    ret
iobp_verify_idtr endp

; Return AX=0 on success, 1 on rolled-back failure, 2 if residency is needed.
iobp_arm proc near
    pushf
    cli
    cmp byte ptr [iobp_ivt_mode], 0
    je short iobp_arm_vector
    call iobp_prepare_ivt
    lidt fword ptr [iobp_private_idtr]
    mov si, offset iobp_private_idtr
    call iobp_verify_idtr
    jc iobp_arm_failed
    jmp short iobp_arm_registers
iobp_arm_vector:
    mov dx, offset iobp_int1
    call iobp_hook_int1
iobp_arm_registers:
    mov eax, dword ptr [iobp_saved_cr4]
    or eax, 8
    mov cr4, eax
    mov eax, dword ptr [iobp_saved_dr6]
    and eax, 0FFFF1FF0h           ; clear stale B0..B3, BD, BS, BT
    mov dr6, eax
    movzx eax, word ptr [iobp_blocks]
    mov dr0, eax
    cmp byte ptr [iobp_count], 1
    je short iobp_enable
    movzx eax, word ptr [iobp_blocks+6]
    mov dr1, eax
    cmp byte ptr [iobp_count], 2
    je short iobp_enable
    movzx eax, word ptr [iobp_blocks+12]
    mov dr2, eax
    cmp byte ptr [iobp_count], 3
    je short iobp_enable
    movzx eax, word ptr [iobp_blocks+18]
    mov dr3, eax
iobp_enable:
    mov eax, dword ptr [iobp_control]
    mov dr7, eax                  ; arm only after vector and routing are ready
    mov eax, cr4
    test al, 8
    jz short iobp_arm_failed
    mov eax, dr7
    xor eax, dword ptr [iobp_control]
    test eax, 0FFFF20FFh          ; R/W, LEN, GD and enables; ignore LE/GE
    jnz short iobp_arm_failed
    mov eax, dr0
    movzx ebx, word ptr [iobp_blocks]
    cmp eax, ebx
    jne short iobp_arm_failed
    cmp byte ptr [iobp_count], 1
    je short iobp_armed
    mov eax, dr1
    movzx ebx, word ptr [iobp_blocks+6]
    cmp eax, ebx
    jne short iobp_arm_failed
    cmp byte ptr [iobp_count], 2
    je short iobp_armed
    mov eax, dr2
    movzx ebx, word ptr [iobp_blocks+12]
    cmp eax, ebx
    jne short iobp_arm_failed
    cmp byte ptr [iobp_count], 3
    je short iobp_armed
    mov eax, dr3
    movzx ebx, word ptr [iobp_blocks+18]
    cmp eax, ebx
    jne short iobp_arm_failed
iobp_armed:
    popf
    xor ax, ax
    ret
iobp_arm_failed:
    call iobp_restore_cpu
    jc short iobp_arm_unsafe
    cmp byte ptr [iobp_ivt_mode], 0
    je short iobp_arm_unhook
    lidt fword ptr [iobp_saved_idtr]
    mov si, offset iobp_saved_idtr
    call iobp_verify_idtr
    jc short iobp_arm_unsafe
    jmp short iobp_arm_restored
iobp_arm_unhook:
    call iobp_unhook_int1
iobp_arm_restored:
    popf
    mov ax, 1
    ret
iobp_arm_unsafe:
    popf
    mov ax, 2
    ret
iobp_arm endp

install_iobp:
    mov si, offset iobp_image
    mov cx, iobp_image_end - iobp_image
    cmp byte ptr [iobp_ivt_mode], 0
    je short iobp_check_mode
    mov cx, iobp_ivt_image_end - iobp_image
iobp_check_mode:
    call load_backend
    smsw ax
    test al, 1
    jnz iobp_wrong_mode
    call iobp_check_cpu
    mov dx, offset msg_iobp_cpu
    jc iobp_install_failed
    ; Both the temporary GD probe and the normal backend use physical IVT
    ; entries. Refuse a relocated/truncated IDT before touching any vectors.
    sidt fword ptr [iobp_saved_idtr]
    mov dx, offset msg_iobp_idtr
    cmp dword ptr [iobp_saved_idtr+2], 0
    jne iobp_install_failed
    cmp word ptr [iobp_saved_idtr], 03FFh
    jb iobp_install_failed
    call iobp_pack_ports
    jc iobp_too_many_blocks
    cmp byte ptr [legacy_mode], 0
    jne short iobp_prepare_cpu
    ; The original access must not hit any part of CH365's 256-byte window.
    ; This also excludes the handler's destination ports from its breakpoints.
    mov si, offset port_list
    movzx cx, byte ptr [port_count]
iobp_check_overlap:
    mov ax, word ptr [si]
    and ax, 0FF00h
    cmp ax, word ptr [bar0]
    je iobp_overlap
    add si, 2
    loop iobp_check_overlap
iobp_prepare_cpu:
    call iobp_save_cpu
    mov dx, offset msg_iobp_busy
    jc iobp_install_failed
    cmp byte ptr [legacy_mode], 0
    jne short iobp_install_handler
    call enable_ch365
    jc pci_install_failed
iobp_install_handler:
    call iobp_arm
    cmp ax, 2
    je iobp_rollback_failed
    test ax, ax
    jnz short iobp_setup_failed
    mov dx, offset msg_iobp_ok
    call print_dollar
    movzx ax, byte ptr [iobp_count]
    call print_uint
    mov dx, offset msg_ok_b
    call print_dollar
    cmp byte ptr [iobp_ivt_mode], 0
    je short iobp_install_done
    mov dx, offset msg_iobp_ivt_ok
    call print_dollar
iobp_install_done:
    jmp installation_ready

iobp_wrong_mode:
    mov dx, offset msg_iobp_real
    call print_dollar
    mov ax, 4C07h
    int 21h
iobp_too_many_blocks:
    mov dx, offset msg_iobp_blocks
    call print_dollar
    movzx ax, byte ptr [iobp_count]
    call print_uint
    mov dx, offset msg_iobp_limit
    jmp short iobp_install_failed
iobp_overlap:
    mov dx, offset msg_iobp_overlap
    jmp short iobp_install_failed
iobp_setup_failed:
    call restore_ch365
    mov dx, offset msg_iobp_failed
iobp_install_failed:
    call print_dollar
    mov ax, 4C09h
    int 21h

iobp_rollback_failed:
    ; As for VIA, uncertain live hardware must never point into freed memory.
    mov ax, 352Fh
    int 21h
    mov word ptr [old_int2f], bx
    mov word ptr [old_int2f+2], es
    mov dx, offset mux_handler
    mov ax, 252Fh
    int 21h
    mov dx, offset msg_iobp_unsafe
    call print_dollar
    mov es, word ptr ds:[2Ch]
    mov ah, 49h
    int 21h
    mov dx, word ptr [resident_limit]
    add dx, 15
    shr dx, 4
    mov ax, 3108h
    int 21h

.386
