/* Optional build-host audit: execute original DDK VXDLDR PreScanObjects.
 * Original Microsoft code/data are supplied externally, not redistributed.
 * Only _HeapAllocate is intercepted. No driver entry point or I/O executes. */
#define _WIN32_WINNT 0x0501
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *audit_entry;
unsigned long __cdecl audit_prescan(void *context);
static unsigned char *loader;
static unsigned long loader_size, allocations;
static unsigned char fake_heap[16][4096];
#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "audit failure at line %u: %s\n", (unsigned)__LINE__, #x); exit(1); \
} } while (0)

static unsigned char *read_file(const char *name, unsigned long *size)
{
    FILE *file = fopen(name, "rb");
    unsigned char *bytes;
    long length;
    CHECK(file != NULL && fseek(file, 0, SEEK_END) == 0);
    length = ftell(file); CHECK(length > 0 && length < 1048576);
    *size = (unsigned long)length;
    bytes = (unsigned char *)malloc(*size); CHECK(bytes != NULL);
    CHECK(fseek(file, 0, SEEK_SET) == 0);
    CHECK(fread(bytes, 1, *size, file) == *size);
    fclose(file);
    return bytes;
}

static LONG WINAPI exception_handler(EXCEPTION_POINTERS *exception)
{
    CONTEXT *context = exception->ContextRecord;
    unsigned char *pc = (unsigned char *)context->Eip;
    unsigned long *arguments = (unsigned long *)context->Esp;
    if (pc < loader || pc+6 > loader+loader_size)
        return EXCEPTION_CONTINUE_SEARCH;
    CHECK(pc[0] == 0xcd && pc[1] == 0x20);
    CHECK(*(unsigned long *)(pc+2) == 0x0001004fUL); /* _HeapAllocate */
    CHECK(allocations < 16 && arguments[0] <= sizeof(fake_heap[0]));
    CHECK(arguments[1] == 0); /* No HeapSwappable: locked allocation. */
    context->Eax = (unsigned long)fake_heap[allocations++];
    context->Eip += 6;
    return EXCEPTION_CONTINUE_EXECUTION;
}

int main(int argc, char **argv)
{
    unsigned char *raw, *data, *image, *objects;
    unsigned char context[0x400];
    unsigned long size, data_size, le, table, count, entry, carry, expected;
    PVOID cookie;
    int i;
    CHECK(argc >= 5 && ((argc-3) & 1) == 0);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    raw = read_file(argv[1], &loader_size);
    data = read_file(argv[2], &data_size);
    CHECK(loader_size == 0x1180 && data_size == 0x2c5);
    loader = VirtualAlloc(NULL, loader_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    CHECK(loader != NULL);
    memcpy(loader, raw, loader_size); free(raw);
    CHECK(loader[0x75a] == 0xbe); /* GetObjType's sole table relocation. */
    *(unsigned long *)(loader+0x75b) = (unsigned long)(data+5);
    CHECK(FlushInstructionCache(GetCurrentProcess(), loader, loader_size));
    audit_entry = loader+0x6a0; /* PreScanObjects, verified using VXDLDR.SYM. */
    cookie = AddVectoredExceptionHandler(1, exception_handler); CHECK(cookie != NULL);
    for (i = 3; i < argc; i += 2) {
        image = read_file(argv[i], &size);
        CHECK(size >= 0x40);
        le = *(unsigned long *)(image+0x3c);
        CHECK(le+0xc4 <= size && image[le] == 'L' && image[le+1] == 'E');
        table = *(unsigned long *)(image+le+0x40);
        count = *(unsigned long *)(image+le+0x44);
        entry = *(unsigned long *)(image+le+0x5c);
        CHECK(count > 0 && count <= 16 && le+table+count*24 <= size && le+entry+4 <= size);
        objects = image+le+table;
        memset(context, 0, sizeof(context));
        *(unsigned long *)(context+2) = (unsigned long)objects;
        *(unsigned long *)(context+0x53) = count;
        *(unsigned short *)(context+0x301) = *(unsigned short *)(image+le+entry+2);
        allocations = 0;
        carry = audit_prescan(context);
        expected = strtoul(argv[i+1], NULL, 0);
        printf("DDK PreScanObjects: %s: CF=%lu error=%u allocations=%lu (all locked)\n",
               argv[i], carry, carry ? context[0x0e] : 0, allocations);
        CHECK(carry == (expected != 0));
        if (carry) CHECK(context[0x0e] == expected && allocations == 0);
        else CHECK(allocations == count);
        free(image);
    }
    CHECK(RemoveVectoredExceptionHandler(cookie));
    CHECK(VirtualFree(loader, 0, MEM_RELEASE)); free(data);
    puts("PASS: original DDK loader object pre-scan; no physical I/O or driver execution.");
    return 0;
}
