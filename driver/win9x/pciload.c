/* VXDLDR load/unload diagnostic for a Windows DOS session. */
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void (__far *loader_api)(void);
static char path[260];
static char driver_name[] = "PCIOPL3";

/* AX=function; BX=0 (name-based unload); DS:DX=name; CF/AX=result.
 * Return flags in DX and API result in AX. */
static unsigned long invoke_loader(unsigned function, char *name);
#pragma aux invoke_loader = \
    "xor bx,bx" \
    "call dword ptr loader_api" \
    "sbb dx,dx" \
    parm [ax] [dx] value [dx ax] modify [bx cx si di es];

static void report(unsigned long result)
{
    static const char *errors[] = {
        "success", "out of memory", "DOS is busy", "file open error",
        "file read error", "already loaded", "invalid VxD file",
        "initialization/unload refused", "no such device", "not unloadable",
        "cannot allocate V86 area", "bad API function"
    };
    unsigned code = (unsigned)result;
    printf("VXDLDR: CF=%u AX=%u (%s)\n", (unsigned)(result >> 16) != 0,
           code, code < sizeof(errors)/sizeof(errors[0]) ? errors[code] : "unknown");
}

int main(int argc, char **argv)
{
    union REGS r;
    struct SREGS s;
    unsigned long result;
    const char *windows;
    FILE *file;
    puts("PCI-OPL3 loader diagnostic 0.1");
    if (argc > 2) {
        puts("Usage: PCILOAD [full-path-to-PCIOPL3.VXD]"); return 2;
    }
    memset(&r, 0, sizeof(r));
    r.w.ax = 0x1600;
    int86(0x2f, &r, &r);
    if (r.h.al == 0 || r.h.al == 0x80) {
        puts("Windows enhanced mode not detected."); return 2;
    }
    if (argc == 2) {
        if (strlen(argv[1]) >= sizeof(path)) return 2;
        strcpy(path, argv[1]);
    } else {
        windows = getenv("windir");
        if (!windows) windows = getenv("WINDIR");
        if (!windows || strlen(windows) >= sizeof(path)-20) {
            puts("Specify the full installed VxD path."); return 2;
        }
        strcpy(path, windows); strcat(path, "\\SYSTEM\\PCIOPL3.VXD");
    }
    if (strlen(path) < 11 || stricmp(path+strlen(path)-11, "PCIOPL3.VXD")) {
        puts("This probe only loads PCIOPL3.VXD."); return 2;
    }
    file = fopen(path, "rb");
    if (!file) { printf("Cannot read %s\n", path); return 1; }
    fclose(file); /* Loader must not be called from inside a DOS operation. */
    segread(&s);
    memset(&r, 0, sizeof(r));
    r.w.ax = 0x1684; r.w.bx = 0x27; s.es = 0;
    int86x(0x2f, &r, &r, &s);
    if (s.es == 0 && r.w.di == 0) { puts("VXDLDR API unavailable."); return 1; }
    loader_api = (void (__far *)(void))MK_FP(s.es, r.w.di);
    printf("Load %s\n", path);
    result = invoke_loader(1, path);
    report(result);
    if (result >> 16) {
        puts("No new load to release.");
        return (unsigned)result == 5 ? 0 : 1;
    }
    puts("Image initialized; PCI device not started.");
    puts("Releasing image:");
    result = invoke_loader(2, driver_name);
    report(result);
    return (result >> 16) != 0;
}
