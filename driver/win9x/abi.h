/* Win95 VMM/CONFIGMG definitions. See ABI.md. */
#ifndef PCIOPL3_ABI_H
#define PCIOPL3_ABI_H
#include <stddef.h>
typedef unsigned char U8;
typedef unsigned short U16;
typedef unsigned long U32;
typedef U32 (__cdecl *CM_HANDLER)(U32, U32, U32, U32, U32);

#define CR_SUCCESS           0UL
#define CR_DEFAULT           1UL
#define CR_INVALID_DEVNODE   5UL
#define CR_INVALID_LOG_CONF  7UL
#define CR_FAILURE           0x13UL
#define CR_INVALID_DATA      0x1fUL
#define CR_NO_SUCH_VALUE     0x25UL
#define CR_WRONG_TYPE        0x26UL
#define CONFIG_FILTER        0UL
#define CONFIG_START         1UL
#define CONFIG_STOP          2UL
#define CONFIG_TEST          3UL
#define CONFIG_REMOVE        4UL
#define CONFIG_PREREMOVE     0x0cUL
#define CONFIG_SHUTDOWN      0x0dUL
#define CONFIG_PREREMOVE2    0x0eUL
#define CONFIG_PRESHUTDOWN   0x12UL
#define DLVXD_LOAD_DRIVER    2UL
#define CM_DRIVER_FLAGS      3UL /* DISABLEABLE | REMOVABLE; Win95 flags */
#define CM_REGISTRY_SOFTWARE 1UL
#ifndef REG_DWORD
#define REG_DWORD            4UL
#endif

#pragma pack(push, 1)
typedef struct {
    U16 mem_count;
    U32 mem_base[9];
    U32 mem_length[9];
    U16 mem_attrib[9];
    U16 io_count;
    U16 io_base[20];
    U16 io_length[20];
    U16 irq_count;
    U8 irq[7];
    U8 irq_attrib[7];
    U16 dma_count;
    U8 dma[7];
    U16 dma_attrib[7];
    U8 reserved[3];
} CMCONFIG;
#pragma pack(pop)

typedef char check_u32[(sizeof(U32) == 4) ? 1 : -1];
typedef char check_cmconfig[(sizeof(CMCONFIG) == 216) ? 1 : -1];
typedef char check_io_count[(offsetof(CMCONFIG, io_count) == 92) ? 1 : -1];
typedef char check_io_base[(offsetof(CMCONFIG, io_base) == 94) ? 1 : -1];
typedef char check_io_length[(offsetof(CMCONFIG, io_length) == 134) ? 1 : -1];

/* vwin32.h DIOCParams, 32-bit flat pointers. */
typedef struct {
    U32 internal1, vm, internal2, code;
    void *input;
    U32 input_size;
    void *output;
    U32 output_size;
    U32 *returned;
    void *overlapped;
    U32 device, process;
} OPL_DIOC;
typedef char check_dioc[(sizeof(OPL_DIOC) == 48) ? 1 : -1];
typedef char check_dioc_output[(offsetof(OPL_DIOC, output) == 24) ? 1 : -1];
typedef char check_dioc_returned[(offsetof(OPL_DIOC, returned) == 32) ? 1 : -1];

/* C-stack CONFIGMG services; assembly tail-jumps retain the original frame. */
U32 __cdecl cm_register(U32 node, CM_HANDLER handler, U32 reference, U32 flags);
U32 __cdecl cm_get_config(CMCONFIG *config, U32 node, U32 flags);
U32 __cdecl cm_read_value(U32 node, const char *subkey, const char *name,
                         U32 type, void *data, U32 *size, U32 flags);

U32 __cdecl platform_system_vm(void);
void __cdecl platform_enter(void);
void __cdecl platform_leave(void);
U32 __cdecl platform_hook(U32 port);
U32 __cdecl platform_unhook(U32 port);
U32 __cdecl platform_in(U32 port);
void __cdecl platform_out(U32 port, U32 value);
#endif
