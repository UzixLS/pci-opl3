/* Execute the actual production objects at ring 3 on the build host.
 * VEH catches INT 20h and IN/OUT; NO physical port access is performed.
 * This tests instruction-level ABI glue, not the real Win9x VMM loader. */
#define _WIN32_WINNT 0x0501
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core.h"

U32 captured[8];
void __cdecl call_control(U32 message, U32 node, U32 type);
void __cdecl call_io(U32 vm, U32 type, U32 port, U32 value);
void __cdecl call_ioctl(OPL_DIOC *request);
extern char vxd_code_begin, vxd_code_end;
static CM_HANDLER callback;
static U32 critical, services, port_in, port_out, hook_mask, simulated;
static U32 checks, last_port, last_value, wait_reads;
#define CHECK(x) do { ++checks; if (!(x)) { \
    printf("FAIL ABI line %u: %s\n", (unsigned)__LINE__, #x); exit(1); } } while (0)

static LONG WINAPI handler(EXCEPTION_POINTERS *exception)
{
    CONTEXT *c = exception->ContextRecord;
    U8 *pc = (U8 *)c->Eip;
    U32 service, result = 0;
    U32 *args;
    CMCONFIG *config;
    if (pc < (U8 *)&vxd_code_begin || pc >= (U8 *)&vxd_code_end)
        return EXCEPTION_CONTINUE_SEARCH;
    if (pc[0] == 0xec) { /* IN AL,DX */
        CHECK(critical != 0);
        if ((c->Edx & 0xffff) == 0x61) ++wait_reads;
        else { ++port_in; last_port = c->Edx & 0xffff; }
        c->Eax = (c->Eax & 0xffffff00UL) | 0xa5;
        ++c->Eip;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (pc[0] == 0xee) { /* OUT DX,AL */
        CHECK(critical != 0);
        ++port_out;
        last_port = c->Edx & 0xffff;
        last_value = c->Eax & 0xff;
        ++c->Eip;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (pc[0] != 0xcd || pc[1] != 0x20)
        return EXCEPTION_CONTINUE_SEARCH;
    memcpy(&service, pc + 2, 4);
    ++services;
    args = (U32 *)(c->Esp + 4);
    switch (service & ~0x8000UL) {
    case 0x00010003UL: c->Ebx = 1; break;
    case 0x0001001fUL:
        CHECK(c->Ecx == 0); ++critical;
        c->Eax = c->Ecx = c->Edx = 0xbadc0deUL; /* Test pushad protection. */
        break;
    case 0x00010020UL:
        CHECK(critical != 0); --critical;
        c->Eax = c->Ecx = c->Edx = 0xbadc0deUL;
        break;
    case 0x00010096UL:
        CHECK(critical && c->Edx >= 0x388 && c->Edx <= 0x38b);
        CHECK(c->Esi >= (U32)&vxd_code_begin && c->Esi < (U32)&vxd_code_end);
        CHECK(!(hook_mask & (1UL << (c->Edx - 0x388))));
        hook_mask |= 1UL << (c->Edx - 0x388);
        c->EFlags &= ~1UL;
        break;
    case 0x00010116UL:
        CHECK(critical && c->Edx >= 0x388 && c->Edx <= 0x38b);
        CHECK(hook_mask & (1UL << (c->Edx - 0x388)));
        hook_mask &= ~(1UL << (c->Edx - 0x388));
        c->EFlags &= ~1UL;
        break;
    case 0x0033000eUL:
        CHECK(critical && args[0] == 10 && args[2] == 0 && args[3] == 3);
        callback = (CM_HANDLER)args[1];
        CHECK(callback == config_thunk);
        c->Eax = result;
        break;
    case 0x0033003bUL:
        CHECK(critical && args[1] == 10 && args[2] == 0);
        config = (CMCONFIG *)args[0];
        memset(config, 0, sizeof(*config));
        config->io_count = 1;
        config->io_base[0] = 0xc000;
        config->io_length[0] = 256;
        c->Eax = result;
        break;
    case 0x0033003eUL:
        CHECK(critical && args[0] == 10 && args[1] == 0);
        CHECK(args[3] == REG_DWORD && *(U32 *)args[5] == 4 && args[6] == 1);
        CHECK(!strcmp((char *)args[2], "WaitCycles") || !strcmp((char *)args[2], "SBBase"));
        *(U32 *)args[4] = !strcmp((char *)args[2], "WaitCycles") ? 1 : 0;
        c->Eax = result;
        break;
    case 0x00010094UL:
        CHECK(service & 0x8000);
        CHECK(c->Ebx == 2 && c->Edx == 0x388 && c->Eax == 0x11223344UL);
        CHECK(c->Ebp == 0x12345678UL && c->Esi == 0x55667788UL && c->Edi == 0x99aabbccUL);
        CHECK(critical == 0); /* Delegate before touching arguments or locking. */
        simulated = c->Ecx;
        break;
    default: CHECK(0);
    }
    if (service & 0x8000) {
        c->Eip = *(U32 *)c->Esp;
        c->Esp += 4;
    } else {
        c->Eip += 6;
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void check_preserved(U32 vm, U32 type, U32 port)
{
    CHECK(captured[1] == vm && captured[2] == type && captured[3] == port);
    CHECK(captured[4] == 0x55667788UL && captured[5] == 0x99aabbccUL);
    CHECK(captured[6] == 0x12345678UL && (captured[7] & 0x400)); /* DF restored. */
    CHECK(critical == 0);
}

int main(void)
{
    PVOID cookie;
    U32 before, i;
    OPL_DIOC request;
    OPL_STATUS status;
    U32 returned;
    U32 nonbyte[] = {8, 12, 16, 20, 0x20, 0x64, 0x164, 0x123401e4UL};
    cookie = AddVectoredExceptionHandler(1, handler);
    CHECK(cookie != 0);
    call_control(0x1b, 0, 0);
    CHECK(captured[0] == 1 && !(captured[7] & 1) && critical == 0);
    call_control(0x22, 10, 2);
    CHECK(captured[0] == CR_SUCCESS && (captured[7] & 1));
    CHECK(callback != 0 && critical == 0);
    call_control(0x22, 20, 2);
    CHECK(captured[0] == CR_FAILURE && (captured[7] & 1));
    CHECK(callback(CONFIG_START, 0, 10, 0, 0) == CR_SUCCESS && hook_mask == 15);
    CHECK(critical == 0);
    memset(&request, 0, sizeof(request));
    call_ioctl(&request); /* DIOC_OPEN must return EAX=0, not message 23h. */
    CHECK(captured[0] == 0 && !(captured[7] & 1));
    request.code = OPL_STATUS_IOCTL;
    request.output = &status; request.output_size = sizeof(status);
    request.returned = &returned;
    before = port_in + port_out;
    call_ioctl(&request);
    CHECK(captured[0] == 0 && !(captured[7] & 1) && (captured[7] & 0x400));
    CHECK(captured[4] == (U32)&request && critical == 0);
    CHECK(returned == sizeof(status) && status.version == OPL_DIAG_VERSION);
    CHECK(status.driver_version == OPL_DRIVER_VERSION);
    CHECK(status.active == 1 && status.bar == 0xc000 && status.hook_mask == 15);
    CHECK(status.start_result == CR_SUCCESS && status.start_stage == OPL_STAGE_RUNNING);
    CHECK(before == port_in + port_out); /* Diagnostics must not touch hardware. */
    request.code = 0xffffffffUL;
    call_ioctl(&request); CHECK(captured[0] == 0 && returned == 0);
    before = port_out;
    call_io(2, 4, 0x38a, 0x98765420UL);
    CHECK(captured[0] == 0x98765420UL && port_out == before+1);
    CHECK(last_port == 0xc002 && last_value == 0x20);
    check_preserved(2, 4, 0x38a);
    before = wait_reads;
    call_io(2, 0, 0x388, 0xabcdef00UL);
    CHECK(captured[0] == 0xabcdefa5UL && last_port == 0xc000 && wait_reads == before+1);
    check_preserved(2, 0, 0x388);
    before = port_in;
    call_io(3, 0, 0x388, 0);
    CHECK(captured[0] == 0xff && port_in == before);
    call_control(0x0a, 2, 0);
    call_io(3, 0, 0x388, 0);
    CHECK(captured[0] == 0xa5 && port_in == before+1);
    for (i = 0; i < sizeof(nonbyte)/sizeof(nonbyte[0]); ++i) {
        call_io(2, nonbyte[i], 0x388, 0x11223344UL);
        CHECK(simulated == nonbyte[i]);
        check_preserved(2, nonbyte[i], 0x388);
    }
    call_control(0x1c, 0, 0); CHECK(captured[0] == 0 && (captured[7] & 1));
    CHECK(callback(CONFIG_STOP, 0, 10, 0, 0) == CR_SUCCESS && !hook_mask);
    CHECK(callback(CONFIG_REMOVE, 0, 10, 0, 0) == CR_SUCCESS);
    call_control(0x1c, 0, 0); CHECK(captured[0] == 1 && !(captured[7] & 1));
    CHECK(critical == 0);
    CHECK(RemoveVectoredExceptionHandler(cookie) != 0);
    printf("PASS: %lu machine-code ABI checks; %lu VxD service calls intercepted.\n", checks, services);
    return 0;
}
