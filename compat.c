#include "priv.h"

/*
 * OS compatibility layer:
 *  - native-function table used by every entry point to forward to the system
 *    implementation when it exists (see priv.h);
 *  - GetProcAddress replacement so that code looking up the new APIs on
 *    kernel32 at run time finds this library's versions;
 *  - wrappers over functions that exist on XP but reject flags added later.
 */

NATIVE_PROCS g_native;
BOOL g_fix_flags;

static HINSTANCE our_module;
static ULONG_PTR our_module_end;
static HMODULE real_kernel32;

/* XP SP3 accepts only these LoadLibraryEx flags */
#define XP_LOAD_LIBRARY_FLAGS \
    (DONT_RESOLVE_DLL_REFERENCES | LOAD_LIBRARY_AS_DATAFILE | \
     LOAD_WITH_ALTERED_SEARCH_PATH | LOAD_IGNORE_CODE_AUTHZ_LEVEL)

/* Search flags that let LoadLibraryEx look beyond the system directory */
#define NON_SYSTEM_SEARCH_FLAGS \
    (LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_APPLICATION_DIR | \
     LOAD_LIBRARY_SEARCH_USER_DIRS | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)

/* Clears a range of g_native unless every function in it was found. Functions that
 * work on the same objects must all come from the system or all from this library:
 * Vista has AcquireSRWLock* but not TryAcquireSRWLock*, and running our code on a
 * lock in the system's format (or a native condition variable over our SRW lock)
 * corrupts it. */
static void require_all(FARPROC* first, FARPROC* last)
{
    FARPROC* proc;

    for (proc = first; proc <= last; proc++)
        if (!*proc) break;
    if (proc <= last)
        for (proc = first; proc <= last; proc++) *proc = NULL;
}

void InitializeCompat(HINSTANCE module)
{
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)module;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)((BYTE*)module + dos->e_lfanew);
    BOOL force_xp = GetEnvironmentVariableW(L"KERNELEX_FORCE_XP", NULL, 0) != 0;
    OSVERSIONINFOW version = { sizeof(version) };

    our_module = module;
    our_module_end = (ULONG_PTR)module + nt->OptionalHeader.SizeOfImage;
    real_kernel32 = GetModuleHandleW(L"kernel32.dll");

    /* Strip unsupported flags on XP / Server 2003 (and when forcing the XP paths).
     * RtlGetVersion reports the true version, unlike the shimmed GetVersion. */
    RtlGetVersion(&version);
    g_fix_flags = force_xp || version.dwMajorVersion < 6;

    if (force_xp) return;    /* leave g_native zeroed: always use the XP implementations */

#define RESOLVE(field) *(FARPROC*)&g_native.field = GetProcAddress(real_kernel32, #field)
    RESOLVE(InitializeSRWLock);
    RESOLVE(AcquireSRWLockExclusive);
    RESOLVE(AcquireSRWLockShared);
    RESOLVE(ReleaseSRWLockExclusive);
    RESOLVE(ReleaseSRWLockShared);
    RESOLVE(TryAcquireSRWLockExclusive);
    RESOLVE(TryAcquireSRWLockShared);
    RESOLVE(InitializeConditionVariable);
    RESOLVE(WakeConditionVariable);
    RESOLVE(WakeAllConditionVariable);
    RESOLVE(SleepConditionVariableCS);
    RESOLVE(SleepConditionVariableSRW);
    RESOLVE(InitOnceInitialize);
    RESOLVE(InitOnceBeginInitialize);
    RESOLVE(InitOnceComplete);
    RESOLVE(InitOnceExecuteOnce);
    RESOLVE(InitializeCriticalSectionEx);
    RESOLVE(FlsAlloc);
    RESOLVE(FlsFree);
    RESOLVE(FlsGetValue);
    RESOLVE(FlsSetValue);
    RESOLVE(GetTickCount64);
    RESOLVE(GetFileInformationByHandleEx);
    RESOLVE(SetFileInformationByHandle);
    RESOLVE(GetFinalPathNameByHandleW);
    RESOLVE(GetFinalPathNameByHandleA);
    RESOLVE(CreateSymbolicLinkW);
    RESOLVE(CreateSymbolicLinkA);
    RESOLVE(RaiseFailFastException);
    RESOLVE(InterlockedCompareExchange64);
    RESOLVE(CompareStringOrdinal);
    RESOLVE(CompareStringEx);
#undef RESOLVE

    /* SRW locks and condition variables are one family: SleepConditionVariableSRW
     * operates on the SRW lock */
    require_all((FARPROC*)&g_native.InitializeSRWLock, (FARPROC*)&g_native.SleepConditionVariableSRW);
    require_all((FARPROC*)&g_native.InitOnceInitialize, (FARPROC*)&g_native.InitOnceExecuteOnce);
    require_all((FARPROC*)&g_native.FlsAlloc, (FARPROC*)&g_native.FlsSetValue);
}

/***********************************************************************
 *           GetProcAddress   (kernel32.@)
 *
 * Many run times look the new APIs up dynamically with
 * GetProcAddress(GetModuleHandle("kernel32.dll"), "..."), which would reach
 * the real kernel32 and get NULL on XP. When the request is for a function this
 * library implements, return our version instead; everything else is forwarded.
 */
FARPROC WINAPI GetProcAddress_Ext(HMODULE module, LPCSTR name)
{
    if (module == real_kernel32 && (ULONG_PTR)name > 0xffff)    /* by name, not ordinal */
    {
        FARPROC proc = GetProcAddress(our_module, name);

        /* A forwarded export resolves into kernel32, only our own code lies in our module */
        if (proc && (ULONG_PTR)proc >= (ULONG_PTR)our_module && (ULONG_PTR)proc < our_module_end)
            return proc;
    }
    return GetProcAddress(module, name);
}

/* Translates LoadLibraryEx flags newer than XP into ones XP understands. *system_only
 * is set when the caller allows only the system directory, so the library must be
 * taken from there explicitly instead of through the default search order. */
static DWORD fix_load_library_flags(DWORD flags, BOOL has_path, BOOL* system_only)
{
    *system_only = FALSE;

    /* Resource-only loads must stay resource-only: never map the image for execution */
    if (flags & (LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_AS_DATAFILE_EXCLUSIVE))
        flags |= LOAD_LIBRARY_AS_DATAFILE;

    if (has_path)
    {
        /* Dependencies are searched for in the directory of the DLL first */
        if (flags & LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR)
            flags |= LOAD_WITH_ALTERED_SEARCH_PATH;
    }
    else if ((flags & LOAD_LIBRARY_SEARCH_SYSTEM32) && !(flags & NON_SYSTEM_SEARCH_FLAGS))
    {
        /* Falling back to the default search order would also look in the application
         * and current directories, which is what the flag exists to prevent */
        *system_only = TRUE;
        flags |= LOAD_WITH_ALTERED_SEARCH_PATH;
    }
    return flags & XP_LOAD_LIBRARY_FLAGS;
}

static BOOL has_path_w(LPCWSTR name)
{
    for (; *name; name++)
        if (*name == '\\' || *name == '/' || *name == ':') return TRUE;
    return FALSE;
}

static BOOL has_path_a(LPCSTR name)
{
    for (; *name; name++)
        if (*name == '\\' || *name == '/' || *name == ':') return TRUE;
    return FALSE;
}

/***********************************************************************
 *           LoadLibraryExW   (kernel32.@)
 *
 * The LOAD_LIBRARY_SEARCH_* and resource flags are newer than XP and make the real
 * function fail with ERROR_INVALID_PARAMETER; translate them (see above).
 */
HMODULE WINAPI LoadLibraryExW_XP(LPCWSTR name, HANDLE file, DWORD flags)
{
    WCHAR path[MAX_PATH];
    BOOL system_only;
    UINT length;

    if (!g_fix_flags || !name)
        return LoadLibraryExW(name, file, flags);

    flags = fix_load_library_flags(flags, has_path_w(name), &system_only);
    if (system_only)
    {
        length = GetSystemDirectoryW(path, MAX_PATH);
        if (!length || length + 1 + lstrlenW(name) >= MAX_PATH)
        {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return NULL;
        }
        lstrcatW(path, L"\\");
        lstrcatW(path, name);
        name = path;
    }
    return LoadLibraryExW(name, file, flags);
}

/***********************************************************************
 *           LoadLibraryExA   (kernel32.@)
 */
HMODULE WINAPI LoadLibraryExA_XP(LPCSTR name, HANDLE file, DWORD flags)
{
    char path[MAX_PATH];
    BOOL system_only;
    UINT length;

    if (!g_fix_flags || !name)
        return LoadLibraryExA(name, file, flags);

    flags = fix_load_library_flags(flags, has_path_a(name), &system_only);
    if (system_only)
    {
        length = GetSystemDirectoryA(path, MAX_PATH);
        if (!length || length + 1 + lstrlenA(name) >= MAX_PATH)
        {
            SetLastError(ERROR_FILENAME_EXCED_RANGE);
            return NULL;
        }
        lstrcatA(path, "\\");
        lstrcatA(path, name);
        name = path;
    }
    return LoadLibraryExA(name, file, flags);
}

/***********************************************************************
 *           FindFirstFileExW   (kernel32.@)
 *
 * FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH and FIND_FIRST_EX_ON_DISK_ENTRIES_ONLY
 * are newer than XP. Fall back to FindExInfoStandard (which also fills
 * cAlternateFileName, a superset) and keep only the flag XP knows.
 */
HANDLE WINAPI FindFirstFileExW_XP(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data,
    FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    if (g_fix_flags)
    {
        if (level == FindExInfoBasic) level = FindExInfoStandard;
        flags &= FIND_FIRST_EX_CASE_SENSITIVE;
    }
    return FindFirstFileExW(name, level, data, op, filter, flags);
}

/***********************************************************************
 *           FindFirstFileExA   (kernel32.@)
 */
HANDLE WINAPI FindFirstFileExA_XP(LPCSTR name, FINDEX_INFO_LEVELS level, LPVOID data,
    FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags)
{
    if (g_fix_flags)
    {
        if (level == FindExInfoBasic) level = FindExInfoStandard;
        flags &= FIND_FIRST_EX_CASE_SENSITIVE;
    }
    return FindFirstFileExA(name, level, data, op, filter, flags);
}

/***********************************************************************
 *           CreateProcessW   (kernel32.@)
 *
 * EXTENDED_STARTUPINFO_PRESENT and the STARTUPINFOEX attribute list are newer
 * than XP. Pass only the plain STARTUPINFOW part; the process still starts, but
 * the attribute list is lost. Notably, without PROC_THREAD_ATTRIBUTE_HANDLE_LIST
 * a child created with bInheritHandles=TRUE inherits every inheritable handle.
 */
BOOL WINAPI CreateProcessW_XP(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES proc_attr,
    LPSECURITY_ATTRIBUTES thread_attr, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR dir,
    LPSTARTUPINFOW startup, LPPROCESS_INFORMATION info)
{
    if (g_fix_flags && (flags & EXTENDED_STARTUPINFO_PRESENT) && startup)
    {
        STARTUPINFOW plain = *startup;    /* the base of the STARTUPINFOEXW the caller passed */

        plain.cb = sizeof(plain);
        return CreateProcessW(app, cmd, proc_attr, thread_attr, inherit,
            flags & ~EXTENDED_STARTUPINFO_PRESENT, env, dir, &plain, info);
    }
    return CreateProcessW(app, cmd, proc_attr, thread_attr, inherit, flags, env, dir, startup, info);
}

/***********************************************************************
 *           CreateProcessA   (kernel32.@)
 */
BOOL WINAPI CreateProcessA_XP(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES proc_attr,
    LPSECURITY_ATTRIBUTES thread_attr, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir,
    LPSTARTUPINFOA startup, LPPROCESS_INFORMATION info)
{
    if (g_fix_flags && (flags & EXTENDED_STARTUPINFO_PRESENT) && startup)
    {
        STARTUPINFOA plain = *startup;

        plain.cb = sizeof(plain);
        return CreateProcessA(app, cmd, proc_attr, thread_attr, inherit,
            flags & ~EXTENDED_STARTUPINFO_PRESENT, env, dir, &plain, info);
    }
    return CreateProcessA(app, cmd, proc_attr, thread_attr, inherit, flags, env, dir, startup, info);
}
