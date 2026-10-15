.model tiny
.386
.code
org 100h

entry:
    jmp start

MAX_PORTS equ 16
MUX_AX equ 0D7F0h
MUX_BX equ 04F50h
MUX_CX equ 0334Ch
MUX_REPLY equ 0504Fh
CH365_VENDOR equ 4348h
CH365_DEVICE equ 5049h

; Keep the dispatch table resident. Each /P switch fills one entry.
io_table:
    dw MAX_PORTS * 2 dup (0)

wait_cycles db 1
bar0 dw 0
port_count db 0
port_min dw 0FFFFh
port_max dw 0
old_int2f dd 0

; Microsoft EMM386 calls this routine in ring 0 with 32-bit registers.
; ECX is zero for input and nonzero (4 or 8, depending on EMM386) for output.
io_handler proc far
    push ebx
    push ecx
    push edx

    cmp word ptr cs:[bar0], 0
    je short port_ready
    xor bx, bx
find_mapped_port:
    cmp dx, word ptr cs:[io_table+bx]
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
io_handler endp

; Port 61h is a legacy motherboard port. Reading it has no destructive side
; effects and inserts a real legacy I/O cycle independent of CPU clock speed.
io_wait proc near
    movzx ecx, byte ptr cs:[wait_cycles]
    jecxz short wait_done
    mov dx, 0061h
wait_loop:
    in al, dx
    loop wait_loop
wait_done:
    ret
io_wait endp

; Private installation check. A later copy calls INT 2Fh with three magic
; values; this resident handler replies before the copy registers with EMM386.
mux_handler proc far
    cmp ax, MUX_AX
    jne short mux_chain
    cmp bx, MUX_BX
    jne short mux_chain
    cmp cx, MUX_CX
    jne short mux_chain
    mov ax, MUX_REPLY
    mov bx, MUX_BX
    mov cx, MUX_CX
    iret
mux_chain:
    jmp dword ptr cs:[old_int2f]
mux_handler endp

include via_res.inc

resident_end label byte

legacy_mode db 0
via_mode db 0
device_index dw 0FFFFh
pci_device dw 0
ch365_command dw 0
ch365_changed db 0
pci_expected_word dw 0

banner db 'PCI-OPL3 driver 0.2',13,10,'$'
usage db 'Usage: PCIOPL3 [/L | /D:n] [/W:n] [/P:hhhh ...]',13,10
      db '       PCIOPL3 /VIA [/D:n] [/W:n]',13,10
      db '  Default: redirect 388h-38Bh to CH365 PCI BAR0+0..3',13,10
      db '  /VIA     VIA 686/A/B or 8231 FM trap via NMI; no EMM386',13,10
      db '  /L       legacy mode: IO wait cycles only, no PCI redirect',13,10
      db '  /D:n     CH365 index (0..255); required if more than one',13,10
      db '  /W:n     IO wait cycles (0..255, default 1)',13,10
      db '  /P:hhhh  trapped ports (maximum 16). Default: 388h, 389h, 38Ah, 38Bh',13,10,'$'
msg_no_emm db 'Error: Microsoft EMM386 v4.46+ must be active.',13,10,'$'
msg_bad_arg db 'Error: invalid command line.',13,10,'$'
msg_too_many db 'Error: too many /P ports (maximum 16).',13,10,'$'
msg_install db 'Error: EMM386 refused the I/O virtualization handler.',13,10
            db 'The EMM386 version may be too old or a selected port is already trapped.',13,10,'$'
msg_ok_ports db 'Installed for ports: $'
msg_ok_wait db '; IO wait cycles: $'
msg_ok_b db 13,10,'$'
msg_already db 'Error: PCI-OPL3 driver is already installed.',13,10,'$'
msg_no_pci db 'Error: PCI BIOS is not available.',13,10,'$'
msg_no_device db 'Error: CH365 not found at the selected index.',13,10,'$'
msg_multiple db 'Error: multiple CH365 devices; select one with /D:n (0-based).',13,10,'$'
msg_pci_error db 'Error: PCI BIOS configuration access failed.',13,10,'$'
msg_bad_bar db 'Error: CH365 BAR0 must be an assigned 16-bit I/O range.',13,10,'$'
msg_ok_device db 'CH365 index: $'
msg_ok_bar db '; BAR0: $'
msg_ch365_restore db 'Warning: CH365 command register could not be restored. Reboot.',13,10,'$'

print_dollar proc near
    mov ah, 09h
    int 21h
    ret
print_dollar endp

print_uint proc near
    xor ah, ah
    mov bx, 10
    xor cx, cx
convert_digit:
    xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz short convert_digit
print_digit:
    pop dx
    add dl, '0'
    mov ah, 02h
    int 21h
    loop print_digit
    ret
print_uint endp

print_hex_word proc near
    push ax
    push bx
    push cx
    push dx
    mov bx, ax
    mov cx, 4
hex_print_loop:
    rol bx, 4
    mov dl, bl
    and dl, 0Fh
    add dl, '0'
    cmp dl, '9'
    jbe short hex_digit_ready
    add dl, 'A' - '9' - 1
hex_digit_ready:
    mov ah, 02h
    int 21h
    loop hex_print_loop
    pop dx
    pop cx
    pop bx
    pop ax
    ret
print_hex_word endp

skip_spaces proc near
skip_space_loop:
    jcxz short skip_space_done
    cmp byte ptr [si], ' '
    jne short skip_space_done
    inc si
    dec cl
    jnz short skip_space_loop
skip_space_done:
    ret
skip_spaces endp

parse_args proc near
    mov si, 81h
    xor cx, cx
    mov cl, byte ptr ds:[80h]
parse_next:
    call skip_spaces
    test cx, cx
    jz args_done

    cmp byte ptr [si], '/'
    je have_switch
    cmp byte ptr [si], '-'
    jne args_bad
have_switch:
    inc si
    dec cl
    jz args_bad
    mov al, byte ptr [si]
    and al, 0DFh
    movzx bp, al
    inc si
    dec cl
    cmp al, 'L'
    je parse_legacy
    cmp al, 'V'
    je parse_via
    test cl, cl
    jz args_bad
    cmp byte ptr [si], ':'
    je have_colon
    cmp byte ptr [si], '='
    jne args_bad
have_colon:
    inc si
    dec cl
    jz args_bad

    cmp bp, 'P'
    je parse_port
    cmp bp, 'W'
    je parse_number
    cmp bp, 'D'
    jne args_bad
    cmp word ptr [device_index], 0FFFFh
    jne args_bad

parse_number:
    xor ax, ax
    xor bh, bh
    xor di, di
parse_decimal:
    jcxz decimal_done
    mov bl, byte ptr [si]
    cmp bl, '0'
    jb decimal_done
    cmp bl, '9'
    ja decimal_done
    sub bl, '0'
    mov dx, 10
    mul dx
    or dx, dx
    jnz args_bad
    add ax, bx
    cmp ax, 255
    ja args_bad
    inc di
    inc si
    dec cl
    jmp parse_decimal
decimal_done:
    test di, di
    jz args_bad
    cmp bp, 'D'
    je device_number
    mov byte ptr [wait_cycles], al
    jmp value_done
device_number:
    mov word ptr [device_index], ax
    jmp value_done

parse_legacy:
    mov byte ptr [legacy_mode], 1
    jmp value_done

parse_via:
    cmp cl, 2
    jb args_bad
    mov ax, word ptr [si]
    and ax, 0DFDFh
    cmp ax, 'AI'                  ; little-endian spelling of IA
    jne args_bad
    add si, 2
    sub cl, 2
    mov byte ptr [via_mode], 1
    jmp value_done

parse_port:
    xor ax, ax
    xor di, di
hex_parse_loop:
    jcxz hex_done
    mov dl, byte ptr [si]
    cmp dl, 'a'
    jb short hex_case_ready
    cmp dl, 'f'
    ja short hex_case_ready
    sub dl, 'a' - 'A'
hex_case_ready:
    cmp dl, '0'
    jb hex_done
    cmp dl, '9'
    jbe short hex_decimal_digit
    cmp dl, 'A'
    jb hex_done
    cmp dl, 'F'
    ja hex_done
    sub dl, 'A' - 10
    jmp short hex_digit_value
hex_decimal_digit:
    sub dl, '0'
hex_digit_value:
    cmp di, 4
    jae args_bad
    shl ax, 4
    xor dh, dh
    add ax, dx
    inc di
    inc si
    dec cl
    jmp hex_parse_loop
hex_done:
    test di, di
    jz args_bad
    cmp ax, 0100h
    jb args_bad
    call add_port
    jc too_many_ports

value_done:
    test cx, cx
    jz args_done
    cmp byte ptr [si], ' '
    jne args_bad
    jmp parse_next

args_done:
    cmp byte ptr [via_mode], 0
    je short legacy_args
    cmp byte ptr [legacy_mode], 0
    jne args_bad
    cmp byte ptr [port_count], 0
    jne args_bad                  ; VIA has a fixed hardware FM decode
legacy_args:
    cmp byte ptr [legacy_mode], 0
    je short ports_args
    cmp word ptr [device_index], 0FFFFh
    jne args_bad
ports_args:
    cmp byte ptr [port_count], 0
    jne args_ok
default_ports:
    mov ax, 0388h
default_port_loop:
    call add_port
    inc ax
    cmp ax, 038Ch
    jb short default_port_loop
args_ok:
    clc
    ret

too_many_ports:
    mov dx, offset msg_too_many
    stc
    ret
args_bad:
    mov dx, offset msg_bad_arg
    stc
    ret
parse_args endp

; Add AX to the dispatch table. Duplicate ports are accepted but ignored.
add_port proc near
    push ax
    push bx
    push cx
    push di

    xor cx, cx
    mov cl, byte ptr [port_count]
    mov di, offset io_table
find_port:
    jcxz short append_port
    cmp ax, word ptr [di]
    je short port_added
    add di, 4
    loop find_port

append_port:
    cmp byte ptr [port_count], MAX_PORTS
    jae short port_list_full
    mov word ptr [di], ax
    mov word ptr [di+2], offset io_handler
    cmp ax, word ptr [port_min]
    jae short min_ready
    mov word ptr [port_min], ax
min_ready:
    cmp ax, word ptr [port_max]
    jbe short max_ready
    mov word ptr [port_max], ax
max_ready:
    inc byte ptr [port_count]
port_added:
    clc
    jmp short add_port_done
port_list_full:
    stc
add_port_done:
    pop di
    pop cx
    pop bx
    pop ax
    ret
add_port endp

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

include via_init.inc

start:
    push cs
    pop ds

    mov dx, offset banner
    call print_dollar
    call parse_args
    jnc short install
    call print_dollar
    mov dx, offset usage
    call print_dollar
    mov ax, 4C01h
    int 21h

install:
    ; EMM386 permits more than one handler for the same ports, so perform our
    ; own installation check before registering another resident instance.
    mov ax, MUX_AX
    mov bx, MUX_BX
    mov cx, MUX_CX
    int 2Fh
    cmp ax, MUX_REPLY
    jne short not_installed
    cmp bx, MUX_BX
    jne short not_installed
    cmp cx, MUX_CX
    je already_installed
not_installed:
    cmp byte ptr [via_mode], 0
    jne install_via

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
    mov si, offset io_table
    mov di, offset resident_end
    int 2Fh
    jc install_failed

installation_ready:
    ; Publish our presence only after the selected backend is installed.
    mov ax, 352Fh
    int 21h
    mov word ptr [old_int2f], bx
    mov word ptr [old_int2f+2], es
    mov dx, offset mux_handler
    mov ax, 252Fh
    int 21h

    cmp byte ptr [legacy_mode], 0
    jne short print_ports
    mov dx, offset msg_ok_device
    call print_dollar
    mov ax, word ptr [device_index]
    call print_uint
    mov dx, offset msg_ok_bar
    call print_dollar
    mov ax, word ptr [bar0]
    call print_hex_word
    mov dx, offset msg_ok_b
    call print_dollar
print_ports:
    mov dx, offset msg_ok_ports
    call print_dollar
    xor cx, cx
    mov cl, byte ptr [port_count]
    mov si, offset io_table
print_port_list:
    mov ax, word ptr [si]
    call print_hex_word
    mov dl, 'h'
    mov ah, 02h
    int 21h
    add si, 4
    dec cx
    jz short port_list_done
    mov dl, ','
    mov ah, 02h
    int 21h
    mov dl, ' '
    int 21h
    jmp short print_port_list
port_list_done:
    mov dx, offset msg_ok_wait
    call print_dollar
    xor ax, ax
    mov al, byte ptr [wait_cycles]
    call print_uint
    mov dx, offset msg_ok_b
    call print_dollar

    ; Release the environment block before keeping the resident segment.
    mov es, word ptr ds:[2Ch]
    mov ah, 49h
    int 21h

    mov dx, offset resident_end
    add dx, 15
    mov cl, 4
    shr dx, cl
    mov ax, 3100h
    int 21h

already_installed:
    mov dx, offset msg_already
    call print_dollar
    mov ax, 4C05h
    int 21h

install_failed:
    call restore_ch365
    mov dx, offset msg_install
    call print_dollar
    mov ax, 4C04h
    int 21h

pci_install_failed:
    call restore_ch365
    call print_dollar
    mov ax, 4C06h
    int 21h

end entry
