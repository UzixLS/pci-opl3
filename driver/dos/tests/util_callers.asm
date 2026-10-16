; Standalone fixture: no driver globals, PSP setup or backend includes.
.model tiny
.386
.code
org 100h

entry:
    dw offset skip_spaces, offset parse_dec_u16, offset parse_hex_u16

include util.inc

end entry
