#ifndef PCIOPL3_CORE_H
#define PCIOPL3_CORE_H
#include "abi.h"
#include "diag.h"

/* All entry points are serialized by the VMM critical section in entry.asm. */
U32 __cdecl opl_init(void);
U32 __cdecl opl_exit(void);
U32 __cdecl opl_new_node(U32 node, U32 load_type);
U32 __cdecl opl_config(U32 function, U32 subfunction, U32 node,
                      U32 reference, U32 flags);
U32 __cdecl config_thunk(U32 function, U32 subfunction, U32 node,
                        U32 reference, U32 flags);
U32 __cdecl opl_io(U32 vm, U32 type, U32 port, U32 value);
void __cdecl opl_vm_end(U32 vm);
void __cdecl opl_shutdown(void);
U32 __cdecl opl_ioctl(OPL_DIOC *request);
#endif
