; Shared PCI BIOS / CH365 setup for every backend; nonresident.
; setup_pci uses device_index and sets bar0 plus the saved PCI command.
; setup_pci / enable_ch365 return CF=1 and DS:DX -> message on failure.
; restore_ch365 preserves DX and reports rollback failure itself.
; pci_install_failed restores CH365, prints DS:DX and exits with code 6.
CH365_VENDOR equ 4348h
CH365_DEVICE equ 5049h

pci_device dw 0
ch365_command dw 0
ch365_changed db 0
pci_expected_word dw 0

msg_no_pci db 'Error: PCI BIOS is not available.',13,10,'$'
msg_no_device db 'Error: CH365 not found at the selected index.',13,10,'$'
msg_multiple db 'Error: multiple CH365 devices; select one with /D:n (0-based).',13,10,'$'
msg_pci_error db 'Error: PCI BIOS configuration access failed.',13,10,'$'
msg_bad_bar db 'Error: CH365 BAR0 must be an assigned 16-bit I/O range.',13,10,'$'
msg_ch365_restore db 'Warning: CH365 command register could not be restored. Reboot.',13,10,'$'

; PCI BIOS enumerates matching devices by a zero-based index in SI.
find_ch365 proc near
    mov ax, 0B102h
    mov cx, CH365_DEVICE
    mov dx, CH365_VENDOR
    int 1Ah
    ret
find_ch365 endp

setup_pci proc near
    xor edx, edx
    mov ax, 0B101h
    int 1Ah
    jc pci_missing
    test ah, ah
    jnz pci_missing
    cmp edx, 20494350h             ; 'PCI '
    jne pci_missing

    mov si, word ptr [device_index]
    cmp si, 0FFFFh
    jne short select_device
    xor si, si
    call find_ch365
    jc device_missing
    inc si
    call find_ch365
    jnc multiple_devices
    cmp ah, 86h                   ; device not found
    jne pci_error
    mov word ptr [device_index], 0
    xor si, si
select_device:
    call find_ch365
    jc device_missing
    mov word ptr [pci_device], bx

    mov di, 10h                   ; BAR0
    mov ax, 0B10Ah
    int 1Ah
    jc pci_error
    test ah, ah
    jnz pci_error
    test cl, 1                    ; I/O space, not memory
    jz bad_bar
    and ecx, 0FFFFFFFCh
    cmp ecx, 0100h
    jb bad_bar
    test ecx, 0FFh               ; CH365 BAR0 is a 256-byte I/O window
    jnz bad_bar
    cmp ecx, 0FF00h
    ja bad_bar
    mov word ptr [bar0], cx

    mov bx, word ptr [pci_device]
    mov di, 4                     ; PCI command register
    mov ax, 0B109h
    int 1Ah
    jc pci_error
    test ah, ah
    jnz pci_error
    mov word ptr [ch365_command], cx
pci_ready:
    clc
    ret
pci_missing:
    mov dx, offset msg_no_pci
    jmp short pci_failed
device_missing:
    mov dx, offset msg_no_device
    jmp short pci_failed
multiple_devices:
    mov dx, offset msg_multiple
    jmp short pci_failed
bad_bar:
    mov dx, offset msg_bad_bar
    jmp short pci_failed
pci_error:
    mov dx, offset msg_pci_error
pci_failed:
    stc
    ret
setup_pci endp

; Delay PCI writes until discovery and mode-specific validation have passed.
enable_ch365 proc near
    mov cx, word ptr [ch365_command]
    test cl, 1
    jnz short ch365_enabled
    mov byte ptr [ch365_changed], 1 ; a failed BIOS call may still have written
    or cx, 1
    call write_ch365_command
    jc short ch365_enable_failed
ch365_enabled:
    clc
    ret
ch365_enable_failed:
    mov dx, offset msg_pci_error
    stc
    ret
enable_ch365 endp

write_ch365_command proc near
    mov word ptr [pci_expected_word], cx
    mov bx, word ptr [pci_device]
    mov di, 4
    mov ax, 0B10Ch
    int 1Ah
    jc short ch365_write_failed
    test ah, ah
    jnz short ch365_write_failed
    mov bx, word ptr [pci_device]
    mov di, 4
    mov ax, 0B109h
    int 1Ah
    jc short ch365_write_failed
    test ah, ah
    jnz short ch365_write_failed
    cmp cx, word ptr [pci_expected_word]
    jne short ch365_write_failed
    clc
    ret
ch365_write_failed:
    stc
    ret
write_ch365_command endp

restore_ch365 proc near
    push dx
    cmp byte ptr [ch365_changed], 0
    je short ch365_restore_done
    mov cx, word ptr [ch365_command]
    call write_ch365_command
    jnc short ch365_restore_done
    mov dx, offset msg_ch365_restore
    call print_dollar
ch365_restore_done:
    pop dx
    ret
restore_ch365 endp

pci_install_failed:
    call restore_ch365
    call print_dollar
    mov ax, 4C06h
    int 21h

