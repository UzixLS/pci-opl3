; VMM/CONFIGMG service IDs and control messages. See ABI.md.
VMM_Get_Sys_VM_Handle        equ 00010003h
VMM_Begin_Critical_Section   equ 0001001fh
VMM_End_Critical_Section     equ 00010020h
VMM_Simulate_IO              equ 00010094h
VMM_Install_IO_Handler       equ 00010096h
VMM_Remove_IO_Handler        equ 00010116h
CM_Register_Device_Driver    equ 0033000eh
CM_Get_Alloc_Log_Conf         equ 0033003bh
CM_Read_Registry_Value       equ 0033003eh

SYS_DYNAMIC_DEVICE_INIT equ 001bh
SYS_DYNAMIC_DEVICE_EXIT equ 001ch
PNP_NEW_DEVNODE         equ 0022h
W32_DEVICEIOCONTROL     equ 0023h
VM_TERMINATE            equ 000ah
DESTROY_VM              equ 000ch
SYSTEM_EXIT            equ 0005h

vxdcall macro service
    int 20h
    dd service
endm
vxdjmp macro service
    int 20h
    dd service or 8000h
endm
