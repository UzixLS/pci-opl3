/* PnP and VxD diagnostics for Windows 95/98/Me. */
#include <windows.h>
#include <winver.h>
#include <stdio.h>
#include <string.h>
#include "diag.h"

static void print_value(HKEY key, const char *name)
{
    BYTE data[260];
    DWORD size = sizeof(data), type = 0, number;
    LONG result = RegQueryValueEx(key, name, NULL, &type, data, &size);
    if (result != ERROR_SUCCESS) {
        printf("  %s: registry error %ld\n", name, result);
        return;
    }
    if (type == REG_SZ && size && size <= sizeof(data)) {
        data[sizeof(data)-1] = 0;
        printf("  %s = %s\n", name, (char *)data);
    } else if (type == REG_DWORD && size == sizeof(number)) {
        memcpy(&number, data, sizeof(number));
        printf("  %s = %lu (0x%lx)\n", name, number, number);
    } else {
        printf("  %s: unexpected type %lu, size %lu\n", name, type, size);
    }
}

static DWORD registry_class_report(const char *path)
{
    HKEY root, key;
    DWORD index, size, type, found = 0;
    char subkey[260], driver[260];
    LONG result;
    result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &root);
    if (result != ERROR_SUCCESS) {
        if (result != ERROR_FILE_NOT_FOUND)
            printf("HKLM\\%s: registry error %ld\n", path, result);
        return 0;
    }
    for (index = 0; ; ++index) {
        size = sizeof(subkey);
        result = RegEnumKeyEx(root, index, subkey, &size, NULL, NULL, NULL, NULL);
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result != ERROR_SUCCESS) {
            printf("Registry enumeration: error %ld\n", result);
            break;
        }
        if (RegOpenKeyEx(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS)
            continue;
        size = sizeof(driver);
        result = RegQueryValueEx(key, "DeviceDriver", NULL, &type,
                                (BYTE *)driver, &size);
        driver[sizeof(driver)-1] = 0;
        if (result == ERROR_SUCCESS && type == REG_SZ &&
            !stricmp(driver, "PCIOPL3.VXD")) {
            ++found;
            printf("HKLM\\%s\\%s\n", path, subkey);
            print_value(key, "DriverDesc");
            print_value(key, "DevLoader");
            print_value(key, "DeviceDriver");
            print_value(key, "WaitCycles");
            print_value(key, "SBBase");
        }
        RegCloseKey(key);
    }
    RegCloseKey(root);
    return found;
}

static void registry_report(void)
{
    DWORD found;
    found = registry_class_report("System\\CurrentControlSet\\Services\\Class\\Media");
    found += registry_class_report("System\\CurrentControlSet\\Services\\Class\\System");
    printf("Matching software keys: %lu\n", found);
}

static void file_report(const char *path)
{
    FILE *file = fopen(path, "rb");
    unsigned char buffer[512];
    unsigned long crc = 0xffffffffUL, count = 0;
    size_t size, i;
    unsigned bit;
    if (!file) { printf("File missing/unreadable: %s\n", path); return; }
    while ((size = fread(buffer, 1, sizeof(buffer), file)) != 0) {
        count += size;
        for (i = 0; i < size; ++i) {
            crc ^= buffer[i];
            for (bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320UL : 0);
        }
    }
    if (ferror(file)) printf("File read error: %s\n", path);
    else printf("File %s: %lu bytes, CRC32 %08lX\n", path, count, ~crc);
    fclose(file);
}

static void file_version(const char *path)
{
    DWORD ignored, size;
    UINT length;
    void *data;
    VS_FIXEDFILEINFO *info;
    size = GetFileVersionInfoSize(path, &ignored);
    if (!size) {
        printf("File version unavailable: error %lu\n", GetLastError());
        return;
    }
    data = HeapAlloc(GetProcessHeap(), 0, size);
    if (!data) { puts("File version: out of memory"); return; }
    if (GetFileVersionInfo(path, 0, size, data) &&
        VerQueryValue(data, "\\", (void **)&info, &length) &&
        length >= sizeof(*info) && info->dwSignature == 0xfeef04bdUL) {
        printf("File version: %u.%u.%u.%u\n",
               (unsigned)HIWORD(info->dwFileVersionMS),
               (unsigned)LOWORD(info->dwFileVersionMS),
               (unsigned)HIWORD(info->dwFileVersionLS),
               (unsigned)LOWORD(info->dwFileVersionLS));
    } else {
        puts("File version resource could not be read.");
    }
    HeapFree(GetProcessHeap(), 0, data);
}

static void sbemul_report(void)
{
    static const char path[] = "Software\\Microsoft\\Multimedia\\WDMAudio\\SBEmulator";
    static const char suffix[] = "\\SYSTEM32\\DRIVERS\\SBEMUL.SYS";
    HKEY key;
    LONG result;
    DWORD size, type, soft_fm;
    char file[MAX_PATH], blaster[128];
    puts("SBEMUL configuration and file:");
    printf("HKLM\\%s\n", path);
    result = RegOpenKeyEx(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);
    if (result == ERROR_SUCCESS) {
        size = sizeof(soft_fm);
        type = 0;
        result = RegQueryValueEx(key, "SoftFM", NULL, &type,
                                (BYTE *)&soft_fm, &size);
        if (result == ERROR_FILE_NOT_FOUND)
            puts("  SoftFM: not set");
        else if (result == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(soft_fm))
            printf("  SoftFM = %lu (DWORD)\n", soft_fm);
        else
            printf("  SoftFM: error=%ld type=%lu size=%lu\n", result, type, size);
        RegCloseKey(key);
    } else if (result == ERROR_FILE_NOT_FOUND) {
        puts("  SBEmulator registry key not present.");
    } else {
        printf("  Registry open error %ld\n", result);
    }
    size = GetEnvironmentVariable("BLASTER", blaster, sizeof(blaster));
    if (size && size < sizeof(blaster)) printf("BLASTER=%s\n", blaster);
    else puts("BLASTER is not set or exceeds 127 characters.");
    size = GetWindowsDirectory(file, sizeof(file));
    if (!size || size + sizeof(suffix) > sizeof(file)) {
        puts("Cannot determine the standard SBEMUL.SYS path.");
        return;
    }
    strcat(file, suffix);
    file_report(file);
    if (GetFileAttributes(file) != INVALID_FILE_ATTRIBUTES) file_version(file);
}

int main(int argc, char **argv)
{
    OSVERSIONINFO os;
    OPL_STATUS status;
    HANDLE device;
    DWORD returned, error, size;
    char system[MAX_PATH], path[MAX_PATH+4];
    int load = argc == 2 && !stricmp(argv[1], "/LOAD");
    if (argc > 2 || (argc == 2 && !load)) {
        puts("Usage: PCISTAT [/LOAD] > PCISTAT.TXT");
        puts("/LOAD also attempts to load the installed SYSTEM\\PCIOPL3.VXD.");
        return 2;
    }
    puts("PCI-OPL3 diagnostic 0.1");
    memset(&os, 0, sizeof(os)); os.dwOSVersionInfoSize = sizeof(os);
    if (!GetVersionEx(&os) || os.dwPlatformId != VER_PLATFORM_WIN32_WINDOWS) {
        puts("This diagnostic requires Windows 95/98/Me.");
        return 2;
    }
    printf("Windows %lu.%lu build %lu %s\n", os.dwMajorVersion,
           os.dwMinorVersion, os.dwBuildNumber & 0xffff, os.szCSDVersion);
    registry_report();
    sbemul_report();
    size = GetSystemDirectory(system, sizeof(system));
    if (!size || size >= sizeof(system)-13) {
        puts("Cannot determine SYSTEM directory."); return 2;
    }
    strcat(system, "\\PCIOPL3.VXD");
    file_report(system);
    file_report("PCIOPL3.VXD");
    /* No extension: open an already loaded VxD by its DDB name. */
    device = CreateFile("\\\\.\\PCIOPL3", 0, 0, NULL, 0, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        printf("Open loaded PCIOPL3: Win32 error %lu\n", error);
        if (!load) { puts("Use PCISTAT /LOAD to test the installed image."); return 1; }
        strcpy(path, "\\\\.\\"); strcat(path, system);
        printf("Loading installed image: %s\n", path);
        device = CreateFile(path, 0, 0, NULL, 0, FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (device == INVALID_HANDLE_VALUE) {
            printf("Load failed: Win32 error %lu\n", GetLastError());
            puts("Run PCILOAD in a DOS window for the raw VXDLDR error code.");
            return 1;
        }
        puts("Image loaded; PnP status follows.");
    }
    memset(&status, 0, sizeof(status)); returned = 0;
    if (!DeviceIoControl(device, OPL_STATUS_IOCTL, NULL, 0, &status,
                         sizeof(status), &returned, NULL)) {
        printf("Status request failed: Win32 error %lu\n", GetLastError());
        CloseHandle(device); return 1;
    }
    if (returned != sizeof(status) || status.size != sizeof(status) ||
        status.version != OPL_DIAG_VERSION) {
        printf("Incompatible status: bytes=%lu size=%lu version=%lu\n",
               returned, status.size, status.version);
        CloseHandle(device); return 1;
    }
    printf("Loaded driver: 0.%lu, system VM=%08lX\n", status.driver_version, status.system_vm);
    printf("PnP: last node=%08lX load type=%08lX register result=%08lX\n",
           status.last_node, status.load_type, status.register_result);
    printf("Config: function=%08lX result=%08lX stage=%lu failed port=%04lX\n",
           status.config_function, status.config_result, status.start_stage, status.failed_port);
    printf("Last CONFIG_START result=%08lX\n", status.start_result);
    printf("Current: node=%08lX active=%lu BAR0=%04lX waits=%lu hooks=%03lX owner=%08lX\n",
           status.node, status.active, status.bar, status.waits, status.hook_mask, status.owner);
    puts("FFFFFFFF = notification not received.");
    puts("Stages: 0=none 1=resources 2=WaitCycles 3=SBBase 4=settings 5=hooks 6=running.");
    puts("CR_SUCCESS=0.");
    CloseHandle(device);
    return 0;
}
