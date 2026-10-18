#include "core.h"

#ifndef HOST_TEST
#pragma code_seg("_LTEXT", "LCODE")
#pragma data_seg("_LDATA", "LDATA")
#endif

#define MAX_HOOKS 10
static char wait_name[] = "WaitCycles";
static char sb_name[] = "SBBase";
static struct {
    U32 system_vm;
    U32 node;
    U32 owner;
    U32 bar;
    U32 waits;
    U32 active;
    U32 hook_mask;
    U32 count;
    U16 ports[MAX_HOOKS];
    U8 offsets[MAX_HOOKS];
} state;
static OPL_STATUS diagnostic = {
    sizeof(OPL_STATUS), OPL_DIAG_VERSION,
    0, 0, 0, 0, 0, 0, 0,
    0, OPL_NOT_SEEN, OPL_NOT_SEEN, OPL_NOT_SEEN, OPL_NOT_SEEN, 0, 0, OPL_NOT_SEEN,
    OPL_DRIVER_VERSION
};

static void wait_io(U32 count)
{
    while (count-- != 0)
        (void)platform_in(0x61);
}

/* Driver-generated reset writes need their own conservative timing, even
 * with WaitCycles=0. Guest writes retain their original timing plus waits. */
static void reset_reg(U32 bank, U32 reg, U32 value)
{
    platform_out(state.bar + bank * 2, reg);
    wait_io(state.waits < 6 ? 6 : state.waits);
    platform_out(state.bar + bank * 2 + 1, value);
    wait_io(state.waits < 35 ? 35 : state.waits);
}

static void reset_chip(void)
{
    U32 bank, channel, slot;
    reset_reg(1, 5, 1);       /* Access all 18 channels. */
    reset_reg(1, 4, 0);       /* Disable four-operator pairs. */
    reset_reg(0, 0xbd, 0);    /* Rhythm key-offs. */
    for (bank = 0; bank < 2; ++bank) {
        for (channel = 0; channel < 9; ++channel) {
            reset_reg(bank, 0xb0 + channel, 0);
            reset_reg(bank, 0xa0 + channel, 0);
            reset_reg(bank, 0xc0 + channel, 0);
        }
        for (slot = 0; slot < 22; ++slot) {
            if ((slot & 7) >= 6)
                continue;   /* Unimplemented operator addresses. */
            reset_reg(bank, 0x40 + slot, 0x3f);
            reset_reg(bank, 0x20 + slot, 0);
            reset_reg(bank, 0x60 + slot, 0);
            reset_reg(bank, 0x80 + slot, 0);
            reset_reg(bank, 0xe0 + slot, 0);
        }
    }
    reset_reg(0, 1, 0);
    reset_reg(0, 8, 0);
    reset_reg(0, 2, 0);
    reset_reg(0, 3, 0);
    reset_reg(0, 4, 0x60);    /* Stop and mask both timers. */
    reset_reg(0, 4, 0x80);    /* Clear timer status. */
    reset_reg(1, 5, 0);       /* Return to OPL2-compatible power-on mode. */
}

static U32 remove_hooks(void)
{
    U32 i, bit;
    for (i = state.count; i != 0; ) {
        --i;
        bit = 1UL << i;
        if ((state.hook_mask & bit) && platform_unhook(state.ports[i]))
            state.hook_mask &= ~bit;
    }
    /* A failed removal retains the bit: never unload executable callbacks. */
    return state.hook_mask == 0 ? CR_SUCCESS : CR_FAILURE;
}

static U32 stop_device(U32 hardware_present)
{
    U32 was_active = state.active;
    state.active = 0;
    state.owner = 0;
    if (was_active && hardware_present)
        reset_chip();
    state.bar = 0;
    return remove_hooks();
}

static U32 setting(const char *name, U32 fallback, U32 *value)
{
    U32 result, size = sizeof(U32);
    *value = fallback;
    result = cm_read_value(state.node, 0, name, REG_DWORD, value, &size,
                           CM_REGISTRY_SOFTWARE);
    if (result == CR_NO_SUCH_VALUE) {
        *value = fallback;
        return CR_SUCCESS;
    }
    if (result != CR_SUCCESS)
        return result;
    return size == sizeof(U32) ? CR_SUCCESS : CR_INVALID_DATA;
}

static U32 start_device(void)
{
    CMCONFIG config;
    U32 result, waits, sb, i, base, length;
    if (state.active)
        return CR_SUCCESS;
    if (state.hook_mask)
        return CR_FAILURE;
    diagnostic.start_stage = OPL_STAGE_RESOURCES;
    diagnostic.failed_port = 0;
    result = cm_get_config(&config, state.node, 0);
    if (result != CR_SUCCESS)
        return result;
    /* CH365 exposes exactly one I/O BAR (BAR0); its other BAR is MMIO. */
    if (config.io_count != 1)
        return CR_INVALID_LOG_CONF;
    base = config.io_base[0];
    length = config.io_length[0];
    if (base < 0x100 || (base & 3) || length < 4 || base + length > 0x10000UL)
        return CR_INVALID_LOG_CONF;
    diagnostic.start_stage = OPL_STAGE_WAIT;
    result = setting(wait_name, 1, &waits);
    if (result != CR_SUCCESS)
        return result;
    diagnostic.start_stage = OPL_STAGE_SB;
    result = setting(sb_name, 0, &sb);
    if (result != CR_SUCCESS)
        return result;
    diagnostic.start_stage = OPL_STAGE_SETTINGS;
    if (waits > 255 || (sb != 0 && sb != 0x220 && sb != 0x240))
        return CR_INVALID_DATA;
    state.count = 4;
    for (i = 0; i < 4; ++i) {
        state.ports[i] = (U16)(0x388 + i);
        state.offsets[i] = (U8)i;
    }
    if (sb != 0) {
        state.count = 10;
        for (i = 0; i < 6; ++i) {
            state.ports[i + 4] = (U16)(sb + (i < 4 ? i : i + 4));
            state.offsets[i + 4] = (U8)(i & 3);
        }
    }
    diagnostic.start_stage = OPL_STAGE_HOOKS;
    for (i = 0; i < state.count; ++i) {
        if (!platform_hook(state.ports[i])) {
            diagnostic.failed_port = state.ports[i];
            (void)remove_hooks();
            return CR_FAILURE;
        }
        state.hook_mask |= 1UL << i;
    }
    state.bar = base;
    state.waits = waits;
    state.owner = 0;
    reset_chip();
    state.active = 1;
    diagnostic.start_stage = OPL_STAGE_RUNNING;
    return CR_SUCCESS;
}

U32 __cdecl opl_init(void)
{
    state.system_vm = platform_system_vm();
    return state.system_vm != 0;
}

U32 __cdecl opl_exit(void)
{
    /* Configuration Manager must detach before the callback code can go. */
    if (state.node || state.active)
        return 0;
    return remove_hooks() == CR_SUCCESS;
}

static U32 new_node(U32 node, U32 load_type)
{
    U32 result;
    if (load_type != DLVXD_LOAD_DRIVER)
        return CR_DEFAULT;
    if (!node)
        return CR_INVALID_DEVNODE;
    if (state.node == node)
        return CR_SUCCESS;
    if (state.node || state.hook_mask)
        return CR_FAILURE;  /* One physical board per driver instance. */
    state.node = node;
    result = cm_register(node, config_thunk, 0, CM_DRIVER_FLAGS);
    if (result != CR_SUCCESS)
        state.node = 0;
    return result;
}

U32 __cdecl opl_new_node(U32 node, U32 load_type)
{
    diagnostic.last_node = node;
    diagnostic.load_type = load_type;
    diagnostic.register_result = new_node(node, load_type);
    return diagnostic.register_result;
}

static U32 configure(U32 function, U32 subfunction, U32 node,
                      U32 reference, U32 flags)
{
    U32 result;
    (void)subfunction;
    (void)reference;
    (void)flags;
    if (node != state.node || !node)
        return CR_INVALID_DEVNODE;
    switch (function) {
    case CONFIG_START:
        return start_device();
    case CONFIG_TEST:
        return CR_SUCCESS;
    case CONFIG_STOP:
    case CONFIG_PREREMOVE:
    case CONFIG_PREREMOVE2:
    case CONFIG_PRESHUTDOWN:
    case CONFIG_SHUTDOWN:
        return stop_device(1);
    case CONFIG_REMOVE:
        /* May be surprise removal: never access hardware here. */
        result = stop_device(0);
        if (result == CR_SUCCESS)
            state.node = 0;
        return result;
    default:
        return CR_DEFAULT;
    }
}

U32 __cdecl opl_config(U32 function, U32 subfunction, U32 node,
                      U32 reference, U32 flags)
{
    diagnostic.config_function = function;
    diagnostic.config_result = configure(function, subfunction, node, reference, flags);
    if (function == CONFIG_START)
        diagnostic.start_result = diagnostic.config_result;
    return diagnostic.config_result;
}

U32 __cdecl opl_ioctl(OPL_DIOC *request)
{
    U32 i;
    U32 *output;
    const U32 *source;
    if (!request)
        return 87;              /* ERROR_INVALID_PARAMETER */
    if (request->returned)
        *request->returned = 0;
    if (request->code == 0 || request->code == 0xffffffffUL)
        return 0;               /* DIOC_OPEN / DIOC_CLOSEHANDLE */
    if (request->code != OPL_STATUS_IOCTL)
        return 50;              /* ERROR_NOT_SUPPORTED */
    if (!request->output || request->output_size < sizeof(OPL_STATUS))
        return 122;             /* ERROR_INSUFFICIENT_BUFFER */
    diagnostic.system_vm = state.system_vm;
    diagnostic.node = state.node;
    diagnostic.owner = state.owner;
    diagnostic.active = state.active;
    diagnostic.bar = state.bar;
    diagnostic.waits = state.waits;
    diagnostic.hook_mask = state.hook_mask;
    output = (U32 *)request->output;
    source = (const U32 *)&diagnostic;
    for (i = 0; i < sizeof(OPL_STATUS)/sizeof(U32); ++i)
        output[i] = source[i];   /* No CRT memcpy dependency. */
    if (request->returned)
        *request->returned = sizeof(OPL_STATUS);
    return 0;
}

U32 __cdecl opl_io(U32 vm, U32 type, U32 port, U32 value)
{
    U32 i, result;
    /* Only byte operations arrive here. ASM sends others to Simulate_IO. */
    if (!state.active || !vm || vm == state.system_vm ||
        (state.owner != 0 && state.owner != vm))
        return type == 0 ? (value & 0xffffff00UL) | 0xff : value;
    for (i = 0; i < state.count; ++i)
        if (state.ports[i] == port)
            break;
    if (i == state.count)
        return type == 0 ? (value & 0xffffff00UL) | 0xff : value;
    state.owner = vm;
    port = state.bar + state.offsets[i];
    result = value;
    if (type == 0)
        result = (value & 0xffffff00UL) | (platform_in(port) & 0xff);
    else
        platform_out(port, value & 0xff);
    wait_io(state.waits);
    return result;
}

void __cdecl opl_vm_end(U32 vm)
{
    if (state.owner && state.owner == vm) {
        if (state.active)
            reset_chip();
        state.owner = 0;
    }
}

void __cdecl opl_shutdown(void)
{
    (void)stop_device(1);
}
