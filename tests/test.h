#pragma once

/* kxtest: tests for kernelex.dll. Built like the library itself (no CRT,
 * subsystem 5.01), and only uses APIs available on XP, so it runs on XP as
 * well as on newer Windows. The functions under test are taken from
 * kernelex.dll with GetProcAddress; the native kernel32 versions are only
 * used for extra comparisons when they exist. */

#include "../priv.h"

/* TRUE when the library is forced to run its XP implementations (the default) */
extern BOOL g_force_xp;

void test_print(const char* format, ...);
void test_check(BOOL ok, const char* expr, int line);
#define CHECK(expr) test_check(!!(expr), #expr, __LINE__)

/* The loaded kernelex.dll module */
HMODULE get_kernelex_module(void);

/* Function exported by kernelex.dll; the test run is aborted if it is missing */
void* get_kernelex_proc(const char* name);
#define KERNELEX_PROC(var, name) (*(void**)&(var) = get_kernelex_proc(name))

/* Function exported by the system kernel32.dll; NULL on XP for the new APIs */
#define NATIVE_PROC(var, name) (*(void**)&(var) = (void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name))

typedef DWORD (WINAPI *GET_FINAL_PATH_W)(HANDLE, LPWSTR, DWORD, DWORD);
typedef DWORD (WINAPI *GET_FINAL_PATH_A)(HANDLE, LPSTR, DWORD, DWORD);

/* Creates the directory used by the file tests, returns its full path */
const WCHAR* get_test_dir(void);
/* Checks GetFinalPathNameByHandle for every flag combination on a handle opened with the given full
 * path. strict adds the assertions that only hold for this library's XP implementation, not the
 * native functions it forwards to on newer Windows. */
void check_final_path(HANDLE handle, const WCHAR* path, GET_FINAL_PATH_W pGetW, GET_FINAL_PATH_A pGetA, BOOL strict);

void test_fls(void);
void test_sync(void);
void test_file(void);
void test_normalize(void);
void test_compat(void);
void test_stress(DWORD seconds);
