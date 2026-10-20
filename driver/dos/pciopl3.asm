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

; Shared resident state used by all backends.
wait_cycles db 1
bar0 dw 0
old_int2f dd 0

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
; values; this resident handler replies before the copy installs any backend.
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

; EMM386 is already at its runtime address. The other backends are images
; copied down to backend_start before any of their state or handlers is used.
; Runtime data/entry aliases subtract the image's RELOC distance; internal
; relative branches need no adjustment. Calls out to io_wait add RELOC to
; their assembly-time target so they reach the shared helper after copying.
backend_start label byte
include emm_res.inc
emm_resident_end label byte

; Keep relocation distances even so ALIGN 2 within an image also holds at
; runtime. Copying down may overlap the source, so load_backend copies forward.
if (($ - backend_start) and 1)
    db 0
endif
iobp_image label byte
IOBP_RELOC equ iobp_image - backend_start
include iobp_res.inc
iobp_image_end label byte

; The optional IVT is contiguous with IOBP and uses the same relocation.
include iobp_ivt_res.inc
iobp_ivt_image_end label byte

if (($ - backend_start) and 1)
    db 0
endif
via_image label byte
VIA_RELOC equ via_image - backend_start
include via_res.inc
via_image_end label byte

; Nonresident helpers and backend setup.
include util.inc
include pci_ch365.inc
include emm_init.inc
include via_init.inc
include iobp_init.inc

; DS:SI = selected image, CX = its length. Called before installing hooks,
; probing debug registers or filling backend state. Only the copied image
; and shared prefix survive AH=31h, including an unsafe installation rollback.
load_backend proc near
    pushf
    push es
    push ds
    pop es
    mov di, offset backend_start
    cld
    rep movsb
    mov word ptr [resident_limit], di
    pop es
    popf
    ret
load_backend endp

legacy_mode db 0
emm_mode db 0                    ; explicit /EMM, for backend conflict checks
via_mode db 0
iobp_mode db 0
device_index dw 0FFFFh
resident_limit dw offset emm_resident_end

; Common ordered port list. Each backend builds its own resident dispatch data.
port_count db 0
port_min dw 0FFFFh
port_max dw 0
port_list dw MAX_PORTS dup (0)

banner db 'PCI-OPL3 driver 0.11',13,10,'$'
usage db 'Usage: PCIOPL3 [/EMM] [/L | /D:n] [/W:n] [/ADL] [/SB:220|240|260|280] [/P:hhhh ...]',13,10
      db '       PCIOPL3 /VIA [/D:n] [/W:n]',13,10
      db '       PCIOPL3 /IOBP[:IVT] [/L | /D:n] [/W:n] [/ADL] [/SB:220|240|260|280] [/P:hhhh ...]',13,10
      db '  Default: redirect 388h-38Bh to CH365 PCI BAR0+0..3',13,10
      db '  /EMM       Microsoft EMM386 v4.46+ I/O virtualization (default)',13,10
      db '  /VIA       VIA 686/A/B or 8231 FM trap via NMI',13,10
      db '  /IOBP      CPU I/O breakpoints; real mode, Pentium-class DE required',13,10
      db '  /IOBP:IVT  Private interrupt table for games that overwrite INT 1',13,10
      db '  /L         legacy mode: IO wait cycles only, no PCI redirect',13,10
      db '  /D:n       CH365 index (0..255); required if more than one',13,10
      db '  /W:n       IO wait cycles (0..255, default 1)',13,10
      db '  /P:hhhh    trapped ports (maximum 16). Default: 388h, 389h, 38Ah, 38Bh',13,10
      db '  /ADL       alias for /P:388 /P:389 /P:38A /P:38B',13,10
      db '  /SB:2x0    alias for /P:2x0 /P:2x1 /P:2x2 /P:2x3 /P:2x8 /P:2x9',13,10,'$'
msg_bad_arg db 'Error: invalid command line.',13,10,'$'
msg_too_many db 'Error: too many /P ports (maximum 16).',13,10,'$'
msg_ok_ports db 'Installed for ports: $'
msg_ok_wait db '; IO wait cycles: $'
msg_ok_b db 13,10,'$'
msg_already db 'Error: PCI-OPL3 driver is already installed.',13,10,'$'
msg_ok_device db 'CH365 index: $'
msg_ok_bar db '; BAR0: $'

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
    cmp al, 'E'
    je parse_emm
    cmp al, 'V'
    je parse_via
    cmp al, 'I'
    je parse_iobp
    cmp al, 'A'
    je parse_adl
    cmp al, 'S'
    jne parse_separator
    test cl, cl
    jz args_bad
    mov al, byte ptr [si]
    and al, 0DFh
    cmp al, 'B'
    jne args_bad
    inc si
    dec cl
parse_separator:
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
    cmp bp, 'S'
    je parse_sb
    cmp bp, 'W'
    je parse_number
    cmp bp, 'D'
    jne args_bad
    cmp word ptr [device_index], 0FFFFh
    jne args_bad

parse_number:
    call parse_dec_u16
    jc args_bad
    cmp ax, 255
    ja args_bad                  ; /W and /D accept only byte-sized values
    cmp bp, 'D'
    je device_number
    mov byte ptr [wait_cycles], al
    jmp value_done
device_number:
    mov word ptr [device_index], ax
    jmp value_done

parse_adl:
    cmp cl, 2
    jb args_bad
    mov ax, word ptr [si]
    and ax, 0DFDFh
    cmp ax, 'LD'                  ; little-endian spelling of DL
    jne args_bad
    add si, 2
    sub cl, 2
    mov ax, 0388h
    mov dx, 4
    call add_port_range
    jc too_many_ports
    jmp value_done

parse_sb:
    call parse_hex_u16
    jc args_bad
    cmp di, 4
    ja args_bad
    cmp ax, 0220h
    je short sb_ports
    cmp ax, 0240h
    je short sb_ports
    cmp ax, 0260h
    je short sb_ports
    cmp ax, 0280h
    jne args_bad
sb_ports:
    ; Expand exactly as /P:base..base+3 /P:base+8 /P:base+9.
    ; Mixer and DSP ports are not part of the FM aliases.
    mov dx, 4
    call add_port_range
    jc too_many_ports
    add ax, 4                    ; add_port_range leaves AX = base+4
    mov dx, 2
    call add_port_range
    jc too_many_ports
    jmp value_done

parse_legacy:
    mov byte ptr [legacy_mode], 1
    jmp value_done

parse_emm:
    cmp cl, 2
    jb args_bad
    mov ax, word ptr [si]
    and ax, 0DFDFh
    cmp ax, 'MM'
    jne args_bad
    add si, 2
    sub cl, 2
    mov byte ptr [emm_mode], 1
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

parse_iobp:
    cmp cl, 3
    jb args_bad
    mov ax, word ptr [si]
    and ax, 0DFDFh
    cmp ax, 'BO'                  ; little-endian spelling of OB
    jne args_bad
    mov al, byte ptr [si+2]
    and al, 0DFh
    cmp al, 'P'
    jne args_bad
    add si, 3
    sub cl, 3
    mov byte ptr [iobp_mode], 1
    test cl, cl
    jz value_done
    cmp byte ptr [si], ':'
    jne value_done
    cmp cl, 4
    jb args_bad
    mov ax, word ptr [si+1]
    and ax, 0DFDFh
    cmp ax, 'VI'                  ; little-endian spelling of IV
    jne args_bad
    mov al, byte ptr [si+3]
    and al, 0DFh
    cmp al, 'T'
    jne args_bad
    add si, 4
    sub cl, 4
    mov byte ptr [iobp_ivt_mode], 1
    jmp value_done

parse_port:
    call parse_hex_u16
    jc args_bad
    cmp di, 4
    ja args_bad                  ; /P allows at most four hex digits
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
    cmp byte ptr [emm_mode], 0
    je short via_args
    cmp byte ptr [via_mode], 0
    jne args_bad
    cmp byte ptr [iobp_mode], 0
    jne args_bad
via_args:
    cmp byte ptr [via_mode], 0
    je short legacy_args
    cmp byte ptr [legacy_mode], 0
    jne args_bad
    cmp byte ptr [iobp_mode], 0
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
    mov dx, 4
    call add_port_range           ; an empty list always has room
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

; Add AX to the common port list. Duplicate ports are accepted but ignored.
add_port proc near
    push ax
    push bx
    push cx
    push di

    xor cx, cx
    mov cl, byte ptr [port_count]
    mov di, offset port_list
find_port:
    jcxz short append_port
    cmp ax, word ptr [di]
    je short port_added
    add di, 2
    loop find_port

append_port:
    cmp byte ptr [port_count], MAX_PORTS
    jae short port_list_full
    mov word ptr [di], ax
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

; Append DX consecutive ports starting at AX, using the usual deduplication.
; DX must be nonzero. Return CF=1 if full; on success AX is past the range.
; Preserve SI/CX (the remaining command tail) and the other add_port registers.
add_port_range proc near
add_port_range_next:
    call add_port
    jc short add_port_range_done
    inc ax
    dec dx
    jnz short add_port_range_next
add_port_range_done:
    ret
add_port_range endp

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
    ; Reject another resident instance before installing the selected backend.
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
    ; Discover and report CH365 before checking the selected backend. This
    ; phase only reads PCI configuration; decoding is enabled by the backend
    ; after its own checks pass. /L intentionally does not need PCI at all.
    cmp byte ptr [legacy_mode], 0
    jne short select_backend
    call setup_pci
    jc pci_install_failed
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
select_backend:
    cmp byte ptr [via_mode], 0
    jne install_via
    cmp byte ptr [iobp_mode], 0
    jne install_iobp

    jmp install_emm

installation_ready:
    ; Publish our presence only after the selected backend is installed.
    mov ax, 352Fh
    int 21h
    mov word ptr [old_int2f], bx
    mov word ptr [old_int2f+2], es
    mov dx, offset mux_handler
    mov ax, 252Fh
    int 21h

print_ports:
    mov dx, offset msg_ok_ports
    call print_dollar
    xor cx, cx
    mov cl, byte ptr [port_count]
    mov si, offset port_list
print_port_list:
    mov ax, word ptr [si]
    call print_hex_word
    mov dl, 'h'
    mov ah, 02h
    int 21h
    add si, 2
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

    mov dx, word ptr [resident_limit]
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

end entry
