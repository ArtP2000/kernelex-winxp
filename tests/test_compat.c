#include "test.h"

typedef FARPROC (WINAPI *GET_PROC_ADDRESS)(HMODULE, LPCSTR);
typedef HMODULE (WINAPI *LOAD_LIBRARY_EX_W)(LPCWSTR, HANDLE, DWORD);
typedef HANDLE (WINAPI *FIND_FIRST_FILE_EX_W)(LPCWSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
typedef BOOL (WINAPI *CREATE_PROCESS_W)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL,
    DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);

/* The replacement GetProcAddress must hand out this library's versions of the new
 * APIs when they are looked up on kernel32, and forward everything else. */
static void test_getprocaddress(void)
{
    GET_PROC_ADDRESS pGetProcAddress;
    HMODULE kernelex = get_kernelex_module();
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");

    KERNELEX_PROC(pGetProcAddress, "GetProcAddress");

    /* A new API resolves to our implementation, the same one kernelex exports */
    CHECK(pGetProcAddress(k32, "FlsAlloc") == GetProcAddress(kernelex, "FlsAlloc"));
    CHECK(pGetProcAddress(k32, "GetFinalPathNameByHandleW") == GetProcAddress(kernelex, "GetFinalPathNameByHandleW"));

    /* A plain kernel32 function still resolves to the real kernel32 */
    CHECK(pGetProcAddress(k32, "CreateFileW") == GetProcAddress(k32, "CreateFileW"));

    /* Unknown names and ordinal lookups are forwarded unchanged */
    CHECK(pGetProcAddress(k32, "ThisFunctionDoesNotExist") == NULL);
    CHECK(pGetProcAddress(k32, (LPCSTR)1) == GetProcAddress(k32, (LPCSTR)1));
}

/* TRUE if the module was loaded as a data file / image resource rather than for execution
 * (such handles are tagged in their low bits) */
static BOOL is_resource_handle(HMODULE module)
{
    return ((ULONG_PTR)module & 3) != 0;
}

static void test_loadlibraryex(void)
{
    typedef HMODULE (WINAPI *LOAD_LIBRARY_EX_A)(LPCSTR, HANDLE, DWORD);
    LOAD_LIBRARY_EX_W pLoadLibraryExW;
    LOAD_LIBRARY_EX_A pLoadLibraryExA;
    WCHAR path[MAX_PATH], system_dir[MAX_PATH], loaded[MAX_PATH];
    HMODULE module;

    KERNELEX_PROC(pLoadLibraryExW, "LoadLibraryExW");
    KERNELEX_PROC(pLoadLibraryExA, "LoadLibraryExA");
    GetSystemDirectoryW(system_dir, MAX_PATH);

    /* LOAD_LIBRARY_SEARCH_SYSTEM32 is newer than XP; the wrapper must not let it
     * turn the call into ERROR_INVALID_PARAMETER. */
    lstrcpyW(path, system_dir);
    lstrcatW(path, L"\\version.dll");
    module = pLoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module != NULL);
    if (module) FreeLibrary(module);

    /* With a bare name the library must still come from the system directory only */
    module = pLoadLibraryExW(L"version.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module != NULL);
    if (module)
    {
        CHECK(GetModuleFileNameW(module, loaded, MAX_PATH) && loaded[lstrlenW(system_dir)] == '\\');
        loaded[lstrlenW(system_dir)] = 0;
        CHECK(!lstrcmpiW(loaded, system_dir));
        FreeLibrary(module);
    }
    module = pLoadLibraryExA("version.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module != NULL);
    if (module) FreeLibrary(module);

    /* A resource-only load must never become a load for execution (an image that is not
     * loaded as a module yet is used, otherwise the loader would hand back that module) */
    lstrcpyW(path, system_dir);
    lstrcatW(path, L"\\notepad.exe");
    module = pLoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    CHECK(module != NULL && is_resource_handle(module));
    if (module) FreeLibrary(module);
    module = pLoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE);
    CHECK(module != NULL && is_resource_handle(module));
    if (module) FreeLibrary(module);
}

static void test_findfirstfileex(void)
{
    typedef HANDLE (WINAPI *FIND_FIRST_FILE_EX_A)(LPCSTR, FINDEX_INFO_LEVELS, LPVOID, FINDEX_SEARCH_OPS, LPVOID, DWORD);
    FIND_FIRST_FILE_EX_W pFindFirstFileExW;
    FIND_FIRST_FILE_EX_A pFindFirstFileExA;
    WIN32_FIND_DATAW data;
    WIN32_FIND_DATAA data_a;
    WCHAR pattern[MAX_PATH];
    char pattern_a[MAX_PATH];
    HANDLE find;

    KERNELEX_PROC(pFindFirstFileExW, "FindFirstFileExW");
    KERNELEX_PROC(pFindFirstFileExA, "FindFirstFileExA");

    /* FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH and FIND_FIRST_EX_ON_DISK_ENTRIES_ONLY are newer than XP */
    GetSystemDirectoryW(pattern, MAX_PATH);
    lstrcatW(pattern, L"\\*");
    /* (Windows 10 itself rejects ON_DISK_ENTRIES_ONLY here, so it is only passed to the XP path) */
    find = pFindFirstFileExW(pattern, FindExInfoBasic, &data, FindExSearchNameMatch, NULL,
        FIND_FIRST_EX_LARGE_FETCH | (g_force_xp ? FIND_FIRST_EX_ON_DISK_ENTRIES_ONLY : 0));
    CHECK(find != INVALID_HANDLE_VALUE);
    if (find != INVALID_HANDLE_VALUE) FindClose(find);

    GetSystemDirectoryA(pattern_a, MAX_PATH);
    lstrcatA(pattern_a, "\\*");
    find = pFindFirstFileExA(pattern_a, FindExInfoBasic, &data_a, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    CHECK(find != INVALID_HANDLE_VALUE);
    if (find != INVALID_HANDLE_VALUE) FindClose(find);
}

static void check_process(BOOL created, PROCESS_INFORMATION* info, const char* function)
{
    CHECK(created);
    if (!created)
    {
        test_print("  %s failed with %lu\n", function, GetLastError());
        return;
    }
    CHECK(WaitForSingleObject(info->hProcess, 10000) == WAIT_OBJECT_0);
    CloseHandle(info->hProcess);
    CloseHandle(info->hThread);
}

static void test_createprocess(void)
{
    typedef BOOL (WINAPI *CREATE_PROCESS_A)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL,
        DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    CREATE_PROCESS_W pCreateProcessW;
    CREATE_PROCESS_A pCreateProcessA;
    STARTUPINFOEXW startup;
    STARTUPINFOEXA startup_a;
    PROCESS_INFORMATION info;
    WCHAR command[] = L"cmd.exe /c exit 0";
    char command_a[] = "cmd.exe /c exit 0";

    KERNELEX_PROC(pCreateProcessW, "CreateProcessW");
    KERNELEX_PROC(pCreateProcessA, "CreateProcessA");

    /* EXTENDED_STARTUPINFO_PRESENT with a STARTUPINFOEX is newer than XP */
    memset(&startup, 0, sizeof(startup));
    startup.StartupInfo.cb = sizeof(startup);
    check_process(pCreateProcessW(NULL, command, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
        NULL, NULL, &startup.StartupInfo, &info), &info, "CreateProcessW");

    memset(&startup_a, 0, sizeof(startup_a));
    startup_a.StartupInfo.cb = sizeof(startup_a);
    check_process(pCreateProcessA(NULL, command_a, NULL, NULL, FALSE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
        NULL, NULL, &startup_a.StartupInfo, &info), &info, "CreateProcessA");
}

void test_compat(void)
{
    test_getprocaddress();
    test_loadlibraryex();
    test_findfirstfileex();
    test_createprocess();
    test_print("compatibility tests done\n");
}
