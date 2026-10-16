; Reusable 16-bit DOS output and bounded string-parsing helpers.
; No project globals or PSP access; the caller supplies all input registers.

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

; Skip ASCII spaces (20h), without reading beyond the supplied length.
; In: DS:SI -> buffer, CX = remaining bytes; buffer must not wrap the segment.
; Out: SI -> first non-space or end, CX = remaining bytes.
; Preserves all other registers. Flags are unspecified.
skip_spaces proc near
skip_space_loop:
    jcxz short skip_space_done
    cmp byte ptr [si], ' '
    jne short skip_space_done
    inc si
    dec cx
    jmp short skip_space_loop
skip_space_done:
    ret
skip_spaces endp

; Parse an unsigned decimal prefix, with no sign or leading whitespace.
; In: DS:SI -> buffer, CX = remaining bytes; buffer must not wrap the segment.
; Out: AX = value (0..65535), DI = digits consumed, SI/CX = remaining input.
; CF=0: at least one digit parsed; the first non-digit is left unconsumed.
; CF=1: no digits or overflow. AX/DI describe the valid prefix; the offending
; digit is left unconsumed on overflow. No digits yields AX=DI=0.
; Preserves BX, DX, BP and segment registers. Other flags are unspecified.
parse_dec_u16 proc near
    push bx
    push dx
    xor ax, ax
    xor di, di
dec_parse_loop:
    jcxz short dec_parse_done
    mov bl, byte ptr [si]
    cmp bl, '0'
    jb short dec_parse_done
    cmp bl, '9'
    ja short dec_parse_done
    sub bl, '0'
    xor bh, bh
    cmp ax, 6553                 ; 65535 / 10, with a final digit at most 5
    ja short dec_parse_failed
    jb short dec_accumulate
    cmp bl, 5
    ja short dec_parse_failed
dec_accumulate:
    mov dx, 10
    mul dx
    add ax, bx
    inc si
    dec cx
    inc di
    jmp short dec_parse_loop
dec_parse_done:
    test di, di
    jz short dec_parse_failed
    clc
    jmp short dec_parse_return
dec_parse_failed:
    stc
dec_parse_return:
    pop dx
    pop bx
    ret
parse_dec_u16 endp

; Parse an unsigned hexadecimal prefix (0-9, A-F, a-f), without a 0x prefix.
; Same input, output, failure and preservation contract as parse_dec_u16.
; Leading zeroes count as digits; there is no separate digit-count limit.
parse_hex_u16 proc near
    push dx
    xor ax, ax
    xor di, di
hex_parse_loop:
    jcxz short hex_parse_done
    mov dl, byte ptr [si]
    cmp dl, 'a'
    jb short hex_case_ready
    cmp dl, 'f'
    ja short hex_case_ready
    sub dl, 'a' - 'A'
hex_case_ready:
    cmp dl, '0'
    jb short hex_parse_done
    cmp dl, '9'
    jbe short hex_decimal_digit
    cmp dl, 'A'
    jb short hex_parse_done
    cmp dl, 'F'
    ja short hex_parse_done
    sub dl, 'A' - 10
    jmp short hex_digit_value
hex_decimal_digit:
    sub dl, '0'
hex_digit_value:
    cmp ax, 0FFFh                ; the next shift must fit in 16 bits
    ja short hex_parse_failed
    shl ax, 4
    xor dh, dh
    add ax, dx
    inc si
    dec cx
    inc di
    jmp short hex_parse_loop
hex_parse_done:
    test di, di
    jz short hex_parse_failed
    clc
    jmp short hex_parse_return
hex_parse_failed:
    stc
hex_parse_return:
    pop dx
    ret
parse_hex_u16 endp
