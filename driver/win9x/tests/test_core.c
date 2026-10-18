#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"

#define CHECK(x) do { ++checks; if (!(x)) { \
    printf("FAIL line %u: %s\n", (unsigned)__LINE__, #x); exit(1); } } while (0)
static unsigned checks;
static CMCONFIG resources;
static U32 waits, sb, register_rc, config_rc, read_rc, read_size;
static U32 hooks[10], hook_count, fail_port, unhook_fail;
static U32 reads, writes, wait_reads, last_port, last_value;
static U8 regs[2][256], latch[2];
static U32 live_base;

static void clear_io(void)
{
    reads = writes = wait_reads = last_port = last_value = 0;
}

static void defaults(void)
{
    memset(&resources, 0, sizeof(resources));
    resources.io_count = 1;
    resources.io_base[0] = 0xc000;
    resources.io_length[0] = 256;
    live_base = 0xc000;
    waits = 1;
    sb = register_rc = config_rc = read_rc = fail_port = unhook_fail = 0;
    read_size = 4;
    clear_io();
}

U32 __cdecl platform_system_vm(void) { return 1; }
void __cdecl platform_enter(void) { }
void __cdecl platform_leave(void) { }
U32 __cdecl platform_hook(U32 port)
{
    U32 i;
    if (port == fail_port) return 0;
    for (i = 0; i < hook_count; ++i) CHECK(hooks[i] != port);
    CHECK(hook_count < 10);
    hooks[hook_count++] = port;
    return 1;
}
U32 __cdecl platform_unhook(U32 port)
{
    U32 i;
    if (port == unhook_fail) return 0;
    for (i = 0; i < hook_count; ++i) {
        if (hooks[i] == port) {
            hooks[i] = hooks[--hook_count];
            return 1;
        }
    }
    CHECK(0); /* Must not remove somebody else's handler. */
    return 0;
}
U32 __cdecl platform_in(U32 port)
{
    if (port == 0x61) ++wait_reads;
    else { ++reads; last_port = port; }
    return 0xa5;
}
void __cdecl platform_out(U32 port, U32 value)
{
    U32 offset;
    ++writes;
    last_port = port;
    last_value = value;
    CHECK(port >= live_base && port <= live_base + 3);
    offset = port - live_base;
    if (offset & 1) regs[offset / 2][latch[offset / 2]] = (U8)value;
    else latch[offset / 2] = (U8)value;
}
U32 __cdecl cm_register(U32 node, CM_HANDLER handler, U32 ref, U32 flags)
{
    CHECK(node == 10 || node == 20);
    CHECK(handler == config_thunk && ref == 0 && flags == 3);
    return register_rc;
}
U32 __cdecl cm_get_config(CMCONFIG *config, U32 node, U32 flags)
{
    CHECK(node == 10 && flags == 0);
    *config = resources;
    return config_rc;
}
U32 __cdecl cm_read_value(U32 node, const char *key, const char *name,
                         U32 type, void *value, U32 *size, U32 flags)
{
    CHECK(node == 10 && key == 0 && type == REG_DWORD && flags == 1);
    CHECK(*size == 4);
    *size = read_size;
    *(U32 *)value = strcmp(name, "WaitCycles") == 0 ? waits : sb;
    return read_rc;
}
U32 __cdecl config_thunk(U32 f, U32 s, U32 n, U32 r, U32 flags)
{
    return opl_config(f, s, n, r, flags);
}
static U32 event(U32 function) { return opl_config(function, 0, 10, 0, 0); }
static void attach(void) { CHECK(opl_new_node(10, DLVXD_LOAD_DRIVER) == CR_SUCCESS); }
static void detach(void)
{
    CHECK(event(CONFIG_REMOVE) == CR_SUCCESS);
    CHECK(hook_count == 0);
    CHECK(opl_exit());
}

static void test_routing(void)
{
    U32 i;
    defaults(); attach();
    CHECK(event(CONFIG_START) == CR_SUCCESS && hook_count == 4);
    CHECK(regs[1][5] == 0 && regs[1][4] == 0 && regs[0][0xbd] == 0);
    for (i = 0; i < 9; ++i) CHECK(regs[0][0xb0+i] == 0 && regs[1][0xb0+i] == 0);
    clear_io();
    CHECK(opl_io(1, 4, 0x388, 0x20) == 0x20); /* System VM cannot claim. */
    CHECK(opl_io(1, 0, 0x388, 0x12340000UL) == 0x123400ffUL);
    CHECK(writes == 0 && reads == 0 && wait_reads == 0);
    for (i = 0; i < 4; ++i) {
        clear_io();
        CHECK(opl_io(2, 4, 0x388+i, 0x12345620UL) == 0x12345620UL);
        CHECK(writes == 1 && last_port == 0xc000+i && last_value == 0x20 && wait_reads == 1);
        clear_io();
        CHECK(opl_io(2, 0, 0x388+i, 0xabcdef00UL) == 0xabcdefa5UL);
        CHECK(reads == 1 && last_port == 0xc000+i && wait_reads == 1);
    }
    clear_io();
    CHECK(opl_io(3, 0, 0x388, 0) == 0xff);
    (void)opl_io(3, 4, 0x389, 0xff);
    CHECK(writes == 0 && reads == 0 && wait_reads == 0);
    opl_vm_end(3);
    CHECK(writes == 0);
    opl_vm_end(2);
    CHECK(writes != 0 && regs[0][0x43] == 0x3f && regs[1][0x43] == 0x3f);
    clear_io();
    CHECK(opl_io(3, 0, 0x388, 0) == 0xa5); /* Reads acquire ownership too. */
    CHECK(reads == 1);
    CHECK(event(CONFIG_START) == CR_SUCCESS && hook_count == 4); /* Idempotent. */
    clear_io(); detach();
    CHECK(writes == 0); /* Surprise removal cannot touch vanished hardware. */
    CHECK(opl_io(3, 0, 0x388, 0) == 0xff);
}

static void test_settings(void)
{
    U32 bases[2] = {0x220, 0x240};
    U32 counts[3] = {0, 2, 255};
    U32 b, w, i;
    for (b = 0; b < 2; ++b) for (w = 0; w < 3; ++w) {
        defaults(); sb = bases[b]; waits = counts[w]; attach();
        CHECK(event(CONFIG_START) == CR_SUCCESS && hook_count == 10);
        for (i = 0; i < 6; ++i) {
            clear_io();
            (void)opl_io(2, 4, sb + (i < 4 ? i : i + 4), 0x20);
            CHECK(last_port == 0xc000 + (i & 3) && wait_reads == waits && writes == 1);
        }
        detach();
    }
    defaults(); waits = 256; attach();
    CHECK(event(CONFIG_START) == CR_INVALID_DATA && !hook_count && !writes); detach();
    defaults(); sb = 0x230; attach();
    CHECK(event(CONFIG_START) == CR_INVALID_DATA && !hook_count); detach();
    defaults(); read_rc = CR_NO_SUCH_VALUE; waits = 255; sb = 0x240; attach();
    CHECK(event(CONFIG_START) == CR_SUCCESS && hook_count == 4);
    clear_io(); (void)opl_io(2, 0, 0x388, 0); CHECK(wait_reads == 1); detach();
    defaults(); read_rc = CR_WRONG_TYPE; attach();
    CHECK(event(CONFIG_START) == CR_WRONG_TYPE && !hook_count); detach();
    defaults(); read_size = 2; attach();
    CHECK(event(CONFIG_START) == CR_INVALID_DATA && !hook_count); detach();
}

static void test_resources(void)
{
    U32 i;
    for (i = 0; i < 6; ++i) {
        defaults(); attach();
        switch (i) {
        case 0: resources.io_count = 0; break;
        case 1: resources.io_count = 2; break;
        case 2: resources.io_base[0] = 0; break;
        case 3: resources.io_base[0] = 0xc001; break;
        case 4: resources.io_length[0] = 3; break;
        case 5: resources.io_base[0] = 0xfffc; resources.io_length[0] = 8; break;
        }
        CHECK(event(CONFIG_START) == CR_INVALID_LOG_CONF && !writes && !hook_count);
        detach();
    }
    defaults(); config_rc = CR_FAILURE; attach();
    CHECK(event(CONFIG_START) == CR_FAILURE && !hook_count); detach();
    defaults(); live_base = resources.io_base[0] = 0xfffc; resources.io_length[0] = 4; attach();
    CHECK(event(CONFIG_START) == CR_SUCCESS);
    clear_io(); (void)opl_io(2, 4, 0x38b, 0); CHECK(last_port == 0xffff); detach();
}

static void test_lifecycle(void)
{
    U32 i;
    for (i = 0; i < 10; ++i) {
        defaults(); sb = 0x220; attach();
        fail_port = i < 4 ? 0x388 + i : 0x220 + (i < 8 ? i-4 : i);
        CHECK(event(CONFIG_START) == CR_FAILURE && !hook_count && !writes);
        fail_port = 0;
        CHECK(event(CONFIG_START) == CR_SUCCESS && hook_count == 10);
        detach();
    }
    defaults(); attach(); CHECK(event(CONFIG_START) == CR_SUCCESS);
    CHECK(!opl_exit());
    CHECK(opl_new_node(20, DLVXD_LOAD_DRIVER) == CR_FAILURE);
    CHECK(opl_config(CONFIG_STOP, 0, 20, 0, 0) == CR_INVALID_DEVNODE);
    CHECK(event(0x12345678UL) == CR_DEFAULT);
    CHECK(event(CONFIG_FILTER) == CR_DEFAULT && event(CONFIG_TEST) == CR_SUCCESS);
    clear_io(); CHECK(event(CONFIG_STOP) == CR_SUCCESS && !hook_count && writes);
    clear_io(); CHECK(event(CONFIG_STOP) == CR_SUCCESS && !writes);
    CHECK(opl_io(2, 0, 0x388, 0) == 0xff && !reads);
    live_base = resources.io_base[0] = 0xd000;
    CHECK(event(CONFIG_START) == CR_SUCCESS);
    clear_io(); (void)opl_io(4, 0, 0x388, 0); CHECK(last_port == 0xd000);
    opl_shutdown(); CHECK(!hook_count);
    clear_io(); opl_shutdown(); CHECK(!writes); detach();

    defaults(); attach(); fail_port = 0x38a; unhook_fail = 0x388;
    CHECK(event(CONFIG_START) == CR_FAILURE && hook_count == 1);
    CHECK(!opl_exit());
    CHECK(event(CONFIG_REMOVE) == CR_FAILURE);
    CHECK(event(CONFIG_START) == CR_FAILURE);
    clear_io(); CHECK(opl_io(2, 0, 0x388, 0) == 0xff && !reads);
    unhook_fail = 0; detach();

    defaults(); register_rc = CR_FAILURE;
    CHECK(opl_new_node(10, DLVXD_LOAD_DRIVER) == CR_FAILURE && opl_exit());
    CHECK(opl_new_node(10, 1) == CR_DEFAULT);
    CHECK(opl_new_node(0, DLVXD_LOAD_DRIVER) == CR_INVALID_DEVNODE);
}

static void test_diagnostic(void)
{
    OPL_DIOC request;
    OPL_STATUS status;
    U32 returned;
    memset(&request, 0, sizeof(request));
    request.returned = &returned;
    CHECK(opl_ioctl(0) == 87);
    returned = 123;
    CHECK(opl_ioctl(&request) == 0 && returned == 0);
    request.code = 17;
    CHECK(opl_ioctl(&request) == 50);
    request.code = OPL_STATUS_IOCTL;
    CHECK(opl_ioctl(&request) == 122);
    request.output = &status; request.output_size = sizeof(status)-1;
    memset(&status, 0x5a, sizeof(status));
    CHECK(opl_ioctl(&request) == 122 && status.size == 0x5a5a5a5aUL);
    request.output_size = sizeof(status);
    defaults(); attach(); fail_port = 0x38a;
    CHECK(event(CONFIG_START) == CR_FAILURE);
    clear_io();
    CHECK(opl_ioctl(&request) == 0 && returned == sizeof(status));
    CHECK(status.start_stage == OPL_STAGE_HOOKS && status.failed_port == 0x38a);
    CHECK(status.start_result == CR_FAILURE && status.register_result == CR_SUCCESS);
    CHECK(!status.active && !status.hook_mask && !status.bar && !reads && !writes);
    detach();
    CHECK(opl_ioctl(&request) == 0 && status.start_result == CR_FAILURE);
    CHECK(status.config_function == CONFIG_REMOVE && status.node == 0);
    request.returned = 0;
    CHECK(opl_ioctl(&request) == 0);
}

int main(void)
{
    CHECK(opl_init());
    test_routing(); test_settings(); test_resources(); test_lifecycle();
    test_diagnostic();
    printf("PASS: %u checks (routing, waits, ownership, resources, PnP and rollback).\n", checks);
    return 0;
}
