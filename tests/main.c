#include "test.h"
#include <stdarg.h>

/*
 * Usage: kxtest.exe [-s seconds] [-native] [path to kernelex.dll]
 *
 *  -s       duration of the SRW lock / condition variable stress test (default 3, 0 to skip)
 *  -native  don't set KERNELEX_FORCE_XP, so on Vista+ the library forwards to the system
 *           functions; by default the test forces the XP code paths so they are exercised
 *           even on a newer OS.
 *
 * Without a path, kernelex.dll is loaded from the directory of kxtest.exe.
 * The exit code is 0 when all checks pass.
 */

static HMODULE kernelex;
static LONG checks, failures;
BOOL g_force_xp = TRUE;    /* whether the library was asked to run its XP code paths */

void test_print(const char* format, ...)
{
    char buffer[1024];
    va_list args;
    DWORD written;
    int len;

    va_start(args, format);
    len = wvsprintfA(buffer, format, args);
    va_end(args);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), buffer, len, &written, NULL);
}

void test_check(BOOL ok, const char* expr, int line)
{
    DWORD error = GetLastError();

    InterlockedIncrement(&checks);
    if (ok) return;
    InterlockedIncrement(&failures);
    test_print("FAIL line %d: %s (last error %lu)\n", line, expr, error);
}

HMODULE get_kernelex_module(void)
{
    return kernelex;
}

void* get_kernelex_proc(const char* name)
{
    void* proc = (void*)GetProcAddress(kernelex, name);

    if (!proc)
    {
        test_print("kernelex.dll doesn't export %s\n", name);
        ExitProcess(2);
    }
    return proc;
}

/* Splits off the next command line argument, honoring quotes */
static WCHAR* next_arg(WCHAR** cmdline)
{
    WCHAR *p = *cmdline, *start;

    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return NULL;

    if (*p == '"')
    {
        start = ++p;
        while (*p && *p != '"') p++;
    }
    else
    {
        start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    if (*p) *p++ = 0;
    *cmdline = p;
    return start;
}

void __cdecl TestMain(void)
{
    static WCHAR cmdline_buffer[4096];
    WCHAR* cmdline = cmdline_buffer;
    const WCHAR* dll_path = L"kernelex.dll";
    DWORD stress_seconds = 3;
    BOOL force_xp = TRUE;
    WCHAR* arg;

    lstrcpynW(cmdline_buffer, GetCommandLineW(), ARRAYSIZE(cmdline_buffer));
    next_arg(&cmdline);    /* program name */
    while ((arg = next_arg(&cmdline)))
    {
        if (!lstrcmpW(arg, L"-s") && (arg = next_arg(&cmdline)))
        {
            for (stress_seconds = 0; *arg >= '0' && *arg <= '9'; arg++)
                stress_seconds = stress_seconds * 10 + (*arg - '0');
        }
        else if (!lstrcmpW(arg, L"-native")) force_xp = FALSE;
        else dll_path = arg;
    }
    g_force_xp = force_xp;

    /* By default make the library run its XP code paths even on a newer OS, so the
     * tests cover them; -native lets the library forward to the system functions. */
    if (force_xp) SetEnvironmentVariableW(L"KERNELEX_FORCE_XP", L"1");
    test_print(force_xp ? "mode: forcing XP code paths\n" : "mode: native fallback where available\n");

    if (!(kernelex = LoadLibraryW(dll_path)))
    {
        test_print("Failed to load %ls, error %lu\n", dll_path, GetLastError());
        ExitProcess(2);
    }

    test_fls();
    test_sync();
    test_file();
    test_normalize();
    test_compat();
    if (stress_seconds)
        test_stress(stress_seconds);

    CHECK(FreeLibrary(kernelex));
    test_print("%ld checks, %ld failures\n", checks, failures);
    ExitProcess(failures != 0);
}
