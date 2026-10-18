/* Fixed-size, read-only diagnostic ABI shared with PCISTAT.EXE. */
#ifndef PCIOPL3_DIAG_H
#define PCIOPL3_DIAG_H
#define OPL_STATUS_IOCTL 1UL
#define OPL_DIAG_VERSION 1UL
#define OPL_DRIVER_VERSION 1UL
#define OPL_NOT_SEEN 0xffffffffUL
typedef struct {
    unsigned long size, version;
    unsigned long system_vm, node, owner, active, bar, waits, hook_mask;
    unsigned long last_node, load_type, register_result;
    unsigned long config_function, config_result, start_stage, failed_port;
    unsigned long start_result;
    unsigned long driver_version;
} OPL_STATUS;

/* Stages identify where CONFIG_START stopped; results are CONFIGRET values. */
#define OPL_STAGE_NONE       0UL
#define OPL_STAGE_RESOURCES  1UL
#define OPL_STAGE_WAIT       2UL
#define OPL_STAGE_SB         3UL
#define OPL_STAGE_SETTINGS   4UL
#define OPL_STAGE_HOOKS      5UL
#define OPL_STAGE_RUNNING    6UL
#endif
