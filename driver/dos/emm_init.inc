; Microsoft EMM386 detection and I/O virtualization setup; nonresident.
; Entry: install_emm, after argument parsing and the common presence check.
; Requires a nonempty port_list, port_count/min/max, and legacy_mode.
; Success jumps to installation_ready; PCI errors to pci_install_failed.
msg_no_emm db 'Error: Microsoft EMM386 v4.46+ must be active.',13,10,'$'
msg_emm_install db 'Error: EMM386 refused the I/O virtualization handler.',13,10
                db 'The EMM386 version may be too old or a selected port is already trapped.',13,10,'$'

install_emm:
    ; Never invoke INT 67h in true real mode. On machines without an EMS
    ; manager the vector is not guaranteed to contain a callable handler.
    ; SMSW is unprivileged and reports PE=1 while EMM386 runs DOS in V86 mode.
    smsw ax
    test al, 1
    jz short no_emm

    ; EMM386's installation check is present even when EMS is disabled.
    ; Both signatures are seen in practice; neither one alone is a reliable
    ; Windows-DOS-box test, so accept both and let AX=4A15h validate the API.
    mov ax, 0FFA5h
    int 67h
    cmp ax, 084A5h
    je short emm_present
    cmp ax, 0845Ah
    je short emm_present
no_emm:
    mov dx, offset msg_no_emm
    call print_dollar
    mov ax, 4C03h
    int 21h

emm_present:
    cmp byte ptr [legacy_mode], 0
    jne short install_handler
    call setup_pci
    jc pci_install_failed
    call enable_ch365
    jc pci_install_failed
install_handler:
    ; Convert the common ordered port list to EMM386's port/handler pairs.
    xor cx, cx
    mov cl, byte ptr [port_count]
    mov si, offset port_list
    mov di, offset emm_io_table
emm_table_loop:
    mov ax, word ptr [si]
    mov word ptr [di], ax
    mov word ptr [di+2], offset emm_io_handler
    add si, 2
    add di, 4
    loop emm_table_loop

    xor edx, edx
    mov dx, word ptr [port_min]
    xor eax, eax
    mov ax, word ptr [port_max]
    shl eax, 16
    or edx, eax
    mov ax, 4A15h
    xor bx, bx
    xor cx, cx
    mov cl, byte ptr [port_count]
    mov si, offset emm_io_table
    mov di, offset resident_end
    int 2Fh
    jc emm_install_failed
    jmp installation_ready

emm_install_failed:
    call restore_ch365
    mov dx, offset msg_emm_install
    call print_dollar
    mov ax, 4C04h
    int 21h

