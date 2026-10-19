VIA_VENDOR equ 1106h
VIA_AUDIO equ 3058h

via_device dw 0
via_bridge dw 0
via_original42 db 0
via_original48 db 0
via_expected db 0
via_register dw 0

msg_via_real db 'Error: /VIA requires real mode. Boot DOS without EMM386/QEMM/Windows.',13,10,'$'
msg_via_missing db 'Error: one enabled VIA 1106:3058 audio function is required.',13,10,'$'
msg_via_bridge db 'Error: VIA audio must be function 5 of a 0686h or 8231h bridge.',13,10,'$'
msg_via_bios db 'Error: enable onboard audio and PCI I/O resources in BIOS first.',13,10,'$'
msg_via_bar db 'Error: VIA FM BAR1 must be assigned below 64 KiB, without I/O overlap.',13,10,'$'
msg_via_busy db 'Error: VIA FM trap is already active; remove the other FM TSR first.',13,10,'$'
msg_via_counter db 'Error: CH365 timing counter is not advancing; VIA trap not installed.',13,10,'$'
msg_via_ok db 'VIA NMI mode; south bridge: $'
msg_via_base db '; FM trap BAR1: $'
msg_via_failed db 'Error: VIA FM trap setup failed; original settings restored.',13,10,'$'
msg_via_unsafe db 'Error: PCI configuration rollback failed. NMI handler kept resident.',13,10
               db 'Reboot before running any sound software.',13,10,'$'

; A matching audio device alone is insufficient: verify the companion F0
; ID, assigned resources and ownership before changing any PCI register.
prepare_via proc near
    xor si, si
    call find_via_audio
    jc via_missing
    test ah, ah
    jnz via_missing
    mov word ptr [via_device], bx
    mov si, 1
    call find_via_audio
    jnc via_missing
    cmp ah, 86h
    jne via_pci_error

    mov bx, word ptr [via_device]
    mov al, bl
    and al, 7
    cmp al, 5
    jne via_bad_bridge
    and bl, 0F8h
    xor di, di
    mov ax, 0B10Ah
    int 1Ah
    jc via_pci_error
    test ah, ah
    jnz via_pci_error
    cmp cx, VIA_VENDOR
    jne via_bad_bridge
    shr ecx, 16
    cmp cx, 0686h
    je short via_bridge_ok
    cmp cx, 8231h
    jne via_bad_bridge
via_bridge_ok:
    mov word ptr [via_bridge], cx
    mov bx, word ptr [via_device]
    mov di, 4
    mov ax, 0B109h
    int 1Ah
    jc via_pci_error
    test ah, ah
    jnz via_pci_error
    test cl, 1
    jz via_bios_disabled

    mov bx, word ptr [via_device]
    mov di, 14h                   ; FM trap BAR1 (four read-only I/O bytes)
    mov ax, 0B10Ah
    int 1Ah
    jc via_pci_error
    test ah, ah
    jnz via_pci_error
    test cl, 1
    jz via_bad_bar
    and ecx, 0FFFFFFFCh
    cmp ecx, 0100h
    jb via_bad_bar
    cmp ecx, 0FFFCh
    ja via_bad_bar
    cmp cx, 0388h
    je via_bad_bar
    mov word ptr [via_trap_base], cx
    ; CH365 owns its entire 256-byte window, not just the four OPL bytes.
    and cx, 0FF00h
    cmp cx, word ptr [bar0]
    je via_bad_bar
    cmp word ptr [bar0], 0300h    ; would overlap the fixed FM decode
    je via_bad_bar

    mov di, 42h
    call read_via_byte
    jc via_pci_error
    mov byte ptr [via_original42], cl
    mov di, 48h
    call read_via_byte
    jc via_pci_error
    mov byte ptr [via_original48], cl
    test byte ptr [via_original42], 4
    jz short via_prepared
    test cl, 1                    ; 0 = trap enabled (NMI or SMI)
    jz via_busy
via_prepared:
    clc
    ret
via_missing:
    mov dx, offset msg_via_missing
    jmp short via_prepare_failed
via_bad_bridge:
    mov dx, offset msg_via_bridge
    jmp short via_prepare_failed
via_bios_disabled:
    mov dx, offset msg_via_bios
    jmp short via_prepare_failed
via_bad_bar:
    mov dx, offset msg_via_bar
    jmp short via_prepare_failed
via_busy:
    mov dx, offset msg_via_busy
    jmp short via_prepare_failed
via_pci_error:
    mov dx, offset msg_pci_error
via_prepare_failed:
    stc
    ret
prepare_via endp

find_via_audio proc near
    mov ax, 0B102h
    mov cx, VIA_AUDIO
    mov dx, VIA_VENDOR
    int 1Ah
    ret
find_via_audio endp

read_via_byte proc near
    mov bx, word ptr [via_device]
    mov ax, 0B108h
    int 1Ah
    jc short via_read_failed
    test ah, ah
    jnz short via_read_failed
    clc
    ret
via_read_failed:
    stc
    ret
read_via_byte endp

; Write one configuration byte and read it back. In particular, never
; remove an NMI vector on the strength of an unverified disable request.
write_via_byte proc near
    mov byte ptr [via_expected], cl
    mov word ptr [via_register], di
    mov bx, word ptr [via_device]
    mov ax, 0B10Bh
    int 1Ah
    jc short via_write_failed
    test ah, ah
    jnz short via_write_failed
    mov di, word ptr [via_register]
    call read_via_byte
    jc short via_write_failed
    cmp cl, byte ptr [via_expected]
    jne short via_write_failed
    clc
    ret
via_write_failed:
    stc
    ret
write_via_byte endp

; Real-mode IVT entries are aligned dwords. A single MOV replaces the
; offset:segment pair atomically with respect to NMI delivery. CLI alone
; would not protect two separate 16-bit stores from an NMI.
hook_via_nmi proc near
    pushf
    cli
    push es
    xor ax, ax
    mov es, ax
    mov eax, dword ptr es:[8]
    mov dword ptr [old_int2], eax
    xor eax, eax
    mov ax, cs
    shl eax, 16
    mov ax, offset via_nmi
    mov dword ptr es:[8], eax
    pop es
    popf
    ret
hook_via_nmi endp

unhook_via_nmi proc near
    pushf
    cli
    push es
    xor ax, ax
    mov es, ax
    mov eax, dword ptr [old_int2]
    mov dword ptr es:[8], eax
    pop es
    popf
    ret
unhook_via_nmi endp

arm_via proc near
    mov cl, byte ptr [via_original48]
    or cl, 1                     ; disable trap before enabling FM decode
    mov di, 48h
    call write_via_byte
    jc short arm_via_done
    mov cl, byte ptr [via_original42]
    or cl, 4                     ; ENFM: fixed 388h..38Bh decode
    mov di, 42h
    call write_via_byte
    jc short arm_via_done
    mov cl, byte ptr [via_original48]
    and cl, 0FAh                 ; bit0=0 enable trap, bit2=0 select NMI
    mov di, 48h                  ; preserve FM/SB mixing and reserved bits
    call write_via_byte
arm_via_done:
    ret
arm_via endp

restore_via proc near
    mov cl, byte ptr [via_original48]
    or cl, 1
    mov di, 48h
    call write_via_byte
    jc short restore_via_done
    mov cl, byte ptr [via_original42]
    mov di, 42h
    call write_via_byte
    jc short restore_via_done
    mov cl, byte ptr [via_original48]
    mov di, 48h
    call write_via_byte
restore_via_done:
    ret
restore_via endp

install_via:
    mov word ptr [resident_limit], offset resident_end
    smsw ax
    test al, 1
    jnz via_wrong_mode
    call prepare_via
    jc pci_install_failed
    call enable_ch365
    jc pci_install_failed
    call via_counter_wait        ; needs CH365 I/O decoding, before hooking NMI
    jc via_counter_unavailable
    call hook_via_nmi
    call arm_via
    jc via_arm_failed
    mov dx, offset msg_via_ok
    call print_dollar
    mov ax, word ptr [via_bridge]
    call print_hex_word
    mov dx, offset msg_via_base
    call print_dollar
    mov ax, word ptr [via_trap_base]
    call print_hex_word
    mov dx, offset msg_ok_b
    call print_dollar
    jmp installation_ready

via_counter_unavailable:
    mov dx, offset msg_via_counter
    jmp pci_install_failed       ; restore CH365 command; VIA is untouched

via_wrong_mode:
    mov dx, offset msg_via_real
    call print_dollar
    mov ax, 4C07h
    int 21h

via_arm_failed:
    call restore_via
    jc via_rollback_failed
    call unhook_via_nmi
    mov dx, offset msg_via_failed
    jmp pci_install_failed

via_rollback_failed:
    ; PCI BIOS failure leaves hardware state uncertain. Never release code
    ; which a still-enabled trap could call. Keep CH365 decoding and both
    ; hooks alive, publish presence, return a failure code, and require reboot.
    mov ax, 352Fh
    int 21h
    mov word ptr [old_int2f], bx
    mov word ptr [old_int2f+2], es
    mov dx, offset mux_handler
    mov ax, 252Fh
    int 21h
    mov dx, offset msg_via_unsafe
    call print_dollar
    mov es, word ptr ds:[2Ch]
    mov ah, 49h
    int 21h
    mov dx, word ptr [resident_limit]
    add dx, 15
    shr dx, 4
    mov ax, 3108h
    int 21h
