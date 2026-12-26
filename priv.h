#pragma once

#define WIN32_NO_STATUS
#include <Windows.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#include <winternl.h>
#include <intrin.h>

#define ERR(fmt, ...)  do { } while(0)

#ifndef InterlockedExchangeAdd16
#define InterlockedExchangeAdd16 _InterlockedExchangeAdd16
#endif

/***********************************************************************
 * ntdll definitions missing from the user-mode SDK headers
 */

typedef DWORD WINAPI RTL_RUN_ONCE_INIT_FN(PRTL_RUN_ONCE, PVOID, PVOID*);
typedef RTL_RUN_ONCE_INIT_FN* PRTL_RUN_ONCE_INIT_FN;

typedef enum _EVENT_TYPE {
    NotificationEvent,
    SynchronizationEvent
} EVENT_TYPE;

#define KEYEDEVENT_ALL_ACCESS  (STANDARD_RIGHTS_REQUIRED | 0x0003)

typedef enum _HARDERROR_RESPONSE_OPTION {
    OptionAbortRetryIgnore,
    OptionOk,
    OptionOkCancel,
    OptionRetryCancel,
    OptionYesNo,
    OptionYesNoCancel,
    OptionShutdownSystem
} HARDERROR_RESPONSE_OPTION;

/* Show the hard error message box even if the process disabled it with SetErrorMode */
#define HARDERROR_OVERRIDE_ERRORMODE  0x10000000

typedef enum _RTL_PATH_TYPE {
    RtlPathTypeUnknown,
    RtlPathTypeUncAbsolute,
    RtlPathTypeDriveAbsolute,
    RtlPathTypeDriveRelative,
    RtlPathTypeRooted,
    RtlPathTypeRelative,
    RtlPathTypeLocalDevice,
    RtlPathTypeRootLocalDevice
} RTL_PATH_TYPE;

NTSYSAPI NTSTATUS NTAPI NtCreateEvent(PHANDLE, ACCESS_MASK, const OBJECT_ATTRIBUTES*, EVENT_TYPE, BOOLEAN);
NTSYSAPI NTSTATUS NTAPI NtSetEvent(HANDLE, LONG*);
NTSYSAPI NTSTATUS NTAPI NtCreateKeyedEvent(PHANDLE, ACCESS_MASK, const OBJECT_ATTRIBUTES*, ULONG);
NTSYSAPI NTSTATUS NTAPI NtWaitForKeyedEvent(HANDLE, const void*, BOOLEAN, const LARGE_INTEGER*);
NTSYSAPI NTSTATUS NTAPI NtReleaseKeyedEvent(HANDLE, const void*, BOOLEAN, const LARGE_INTEGER*);
NTSYSAPI NTSTATUS NTAPI NtRaiseHardError(NTSTATUS, ULONG, ULONG, PULONG_PTR, ULONG, PULONG);

NTSYSAPI NTSTATUS NTAPI NtQueryInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
NTSYSAPI NTSTATUS NTAPI NtSetInformationFile(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
NTSYSAPI NTSTATUS NTAPI NtQueryDirectoryFile(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG,
    FILE_INFORMATION_CLASS, BOOLEAN, PUNICODE_STRING, BOOLEAN);
NTSYSAPI NTSTATUS NTAPI NtFsControlFile(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, ULONG, PVOID, ULONG,
    PVOID, ULONG);

NTSYSAPI NTSTATUS NTAPI RtlEnterCriticalSection(RTL_CRITICAL_SECTION*);
NTSYSAPI NTSTATUS NTAPI RtlLeaveCriticalSection(RTL_CRITICAL_SECTION*);
NTSYSAPI NTSTATUS NTAPI RtlInitializeCriticalSectionAndSpinCount(RTL_CRITICAL_SECTION*, ULONG);
NTSYSAPI void NTAPI RtlSetLastWin32Error(DWORD);
NTSYSAPI BOOLEAN NTAPI RtlDosPathNameToNtPathName_U(PCWSTR, PUNICODE_STRING, PWSTR*, PVOID);
NTSYSAPI RTL_PATH_TYPE NTAPI RtlDetermineDosPathNameType_U(PCWSTR);
NTSYSAPI BOOLEAN NTAPI RtlPrefixUnicodeString(const UNICODE_STRING*, const UNICODE_STRING*, BOOLEAN);
NTSYSAPI NTSTATUS NTAPI RtlOemStringToUnicodeString(PUNICODE_STRING, const STRING*, BOOLEAN);
NTSYSAPI NTSTATUS NTAPI RtlGetVersion(OSVERSIONINFOW*);

/***********************************************************************
 * Helpers
 */

static __inline void* heap_alloc(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), 0, size);
}

static __inline void* heap_alloc_zero(SIZE_T size)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
}

static __inline void heap_free(void* mem)
{
    if (mem) HeapFree(GetProcessHeap(), 0, mem);
}

static __inline BOOL set_ntstatus(NTSTATUS status)
{
    /* XP's RtlNtStatusToDosError doesn't know STATUS_TIMEOUT and returns ERROR_MR_MID_NOT_FOUND */
    if (status == STATUS_TIMEOUT) SetLastError(ERROR_TIMEOUT);
    else if (status) SetLastError(RtlNtStatusToDosError(status));
    return !status;
}

/* helper for kernel32->ntdll timeout format conversion */
static __inline LARGE_INTEGER* get_nt_timeout(LARGE_INTEGER* time, DWORD timeout)
{
    if (timeout == INFINITE) return NULL;
    time->QuadPart = -(LONGLONG)UInt32x32To64(timeout, 10000);
    return time;
}

/***********************************************************************
 * Functions implemented in this library
 *
 * Their ntdll counterparts only exist on Vista and later, so they get a
 * "p" prefix: ntdll.lib exports the original names, and a missing
 * definition here would otherwise silently link to an import that XP
 * cannot resolve.
 */

/* alert.c */
NTSTATUS NTAPI NtpAlertThreadByThreadId(HANDLE tid);
NTSTATUS NTAPI NtpWaitForAlertByThreadId(const LARGE_INTEGER* timeout);
void CleanupAlertEvents(void);

/* wait.c */
NTSTATUS WINAPI RtlpWaitOnAddress(const void* addr, const void* cmp, SIZE_T size, const LARGE_INTEGER* timeout);
void WINAPI RtlpWakeAddressAll(const void* addr);
void WINAPI RtlpWakeAddressSingle(const void* addr);

/* srw.c */
void WINAPI RtlpInitializeSRWLock(RTL_SRWLOCK* lock);
void WINAPI RtlpAcquireSRWLockExclusive(RTL_SRWLOCK* lock);
void WINAPI RtlpAcquireSRWLockShared(RTL_SRWLOCK* lock);
void WINAPI RtlpReleaseSRWLockExclusive(RTL_SRWLOCK* lock);
void WINAPI RtlpReleaseSRWLockShared(RTL_SRWLOCK* lock);
BOOLEAN WINAPI RtlpTryAcquireSRWLockExclusive(RTL_SRWLOCK* lock);
BOOLEAN WINAPI RtlpTryAcquireSRWLockShared(RTL_SRWLOCK* lock);

/* condvar.c */
void WINAPI RtlpInitializeConditionVariable(RTL_CONDITION_VARIABLE* variable);
void WINAPI RtlpWakeConditionVariable(RTL_CONDITION_VARIABLE* variable);
void WINAPI RtlpWakeAllConditionVariable(RTL_CONDITION_VARIABLE* variable);
NTSTATUS WINAPI RtlpSleepConditionVariableCS(RTL_CONDITION_VARIABLE* variable, RTL_CRITICAL_SECTION* crit,
    const LARGE_INTEGER* timeout);
NTSTATUS WINAPI RtlpSleepConditionVariableSRW(RTL_CONDITION_VARIABLE* variable, RTL_SRWLOCK* lock,
    const LARGE_INTEGER* timeout, ULONG flags);

/* rtl_runonce.c */
void WINAPI RtlpRunOnceInitialize(RTL_RUN_ONCE* once);
DWORD WINAPI RtlpRunOnceBeginInitialize(RTL_RUN_ONCE* once, ULONG flags, void** context);
DWORD WINAPI RtlpRunOnceComplete(RTL_RUN_ONCE* once, ULONG flags, void* context);
DWORD WINAPI RtlpRunOnceExecuteOnce(RTL_RUN_ONCE* once, PRTL_RUN_ONCE_INIT_FN func, void* param, void** context);
BOOL InitializeRunOnce(void);
void CleanupRunOnce(void);

/* fls.c */
NTSTATUS WINAPI RtlpFlsAlloc(PFLS_CALLBACK_FUNCTION callback, ULONG* index);
NTSTATUS WINAPI RtlpFlsFree(ULONG index);
BOOL InitializeFls(void);
void CleanupFlsThread(void);
void CleanupFls(void);

/* misc.c */
DWORD WINAPI BaseSetLastNTError(NTSTATUS NtStatus);
ULONGLONG WINAPI GetTickCount64_XP(void);
VOID WINAPI RaiseFailFastException_XP(PEXCEPTION_RECORD, PCONTEXT, DWORD);

/* critsect.c */
BOOL WINAPI InitializeCriticalSectionEx_XP(LPCRITICAL_SECTION, DWORD, DWORD);

/* condvarsleep.c */
BOOL WINAPI SleepConditionVariableCS_XP(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
BOOL WINAPI SleepConditionVariableSRW_XP(PCONDITION_VARIABLE, PRTL_SRWLOCK, DWORD, ULONG);

/* initonce.c */
BOOL WINAPI InitOnceBeginInitialize_XP(PINIT_ONCE, DWORD, PBOOL, LPVOID*);
BOOL WINAPI InitOnceComplete_XP(PINIT_ONCE, DWORD, LPVOID);
BOOL WINAPI InitOnceExecuteOnce_XP(PINIT_ONCE, PINIT_ONCE_FN, PVOID, LPVOID*);

/* fls.c */
DWORD WINAPI FlsAlloc_XP(PFLS_CALLBACK_FUNCTION);
BOOL WINAPI FlsFree_XP(DWORD);
PVOID WINAPI FlsGetValue_XP(DWORD);
BOOL WINAPI FlsSetValue_XP(DWORD, PVOID);

/* file.c */
BOOL WINAPI GetFileInformationByHandleEx_XP(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
BOOL WINAPI SetFileInformationByHandle_XP(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
DWORD WINAPI GetFinalPathNameByHandleW_XP(HANDLE, LPWSTR, DWORD, DWORD);
DWORD WINAPI GetFinalPathNameByHandleA_XP(HANDLE, LPSTR, DWORD, DWORD);
BOOLEAN WINAPI CreateSymbolicLinkW_XP(LPCWSTR, LPCWSTR, DWORD);
BOOLEAN WINAPI CreateSymbolicLinkA_XP(LPCSTR, LPCSTR, DWORD);

/***********************************************************************
 * compat.c
 *
 * On Vista and later the functions this library reimplements already exist;
 * g_native holds the system's own versions (resolved by their public name from
 * kernel32) so every entry point can forward to them instead of running the XP
 * fallback, which keeps one binary correct on every OS. The pointers are left
 * NULL on XP, and also when KERNELEX_FORCE_XP is set in the environment, which
 * forces the XP code paths for testing. g_fix_flags tells the wrappers over
 * functions that already exist on XP to strip the flags XP doesn't understand.
 */

/* The field order matters: compat.c treats the SRW lock + condition variable,
 * InitOnce and FLS groups as contiguous ranges (see require_all). */
typedef struct _NATIVE_PROCS
{
    VOID      (WINAPI *InitializeSRWLock)(PRTL_SRWLOCK);
    VOID      (WINAPI *AcquireSRWLockExclusive)(PRTL_SRWLOCK);
    VOID      (WINAPI *AcquireSRWLockShared)(PRTL_SRWLOCK);
    VOID      (WINAPI *ReleaseSRWLockExclusive)(PRTL_SRWLOCK);
    VOID      (WINAPI *ReleaseSRWLockShared)(PRTL_SRWLOCK);
    BOOLEAN   (WINAPI *TryAcquireSRWLockExclusive)(PRTL_SRWLOCK);
    BOOLEAN   (WINAPI *TryAcquireSRWLockShared)(PRTL_SRWLOCK);
    VOID      (WINAPI *InitializeConditionVariable)(PRTL_CONDITION_VARIABLE);
    VOID      (WINAPI *WakeConditionVariable)(PRTL_CONDITION_VARIABLE);
    VOID      (WINAPI *WakeAllConditionVariable)(PRTL_CONDITION_VARIABLE);
    BOOL      (WINAPI *SleepConditionVariableCS)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
    BOOL      (WINAPI *SleepConditionVariableSRW)(PCONDITION_VARIABLE, PRTL_SRWLOCK, DWORD, ULONG);
    VOID      (WINAPI *InitOnceInitialize)(PINIT_ONCE);
    BOOL      (WINAPI *InitOnceBeginInitialize)(PINIT_ONCE, DWORD, PBOOL, LPVOID*);
    BOOL      (WINAPI *InitOnceComplete)(PINIT_ONCE, DWORD, LPVOID);
    BOOL      (WINAPI *InitOnceExecuteOnce)(PINIT_ONCE, PINIT_ONCE_FN, PVOID, LPVOID*);
    BOOL      (WINAPI *InitializeCriticalSectionEx)(LPCRITICAL_SECTION, DWORD, DWORD);
    DWORD     (WINAPI *FlsAlloc)(PFLS_CALLBACK_FUNCTION);
    BOOL      (WINAPI *FlsFree)(DWORD);
    PVOID     (WINAPI *FlsGetValue)(DWORD);
    BOOL      (WINAPI *FlsSetValue)(DWORD, PVOID);
    ULONGLONG (WINAPI *GetTickCount64)(void);
    BOOL      (WINAPI *GetFileInformationByHandleEx)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
    BOOL      (WINAPI *SetFileInformationByHandle)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
    DWORD     (WINAPI *GetFinalPathNameByHandleW)(HANDLE, LPWSTR, DWORD, DWORD);
    DWORD     (WINAPI *GetFinalPathNameByHandleA)(HANDLE, LPSTR, DWORD, DWORD);
    BOOLEAN   (WINAPI *CreateSymbolicLinkW)(LPCWSTR, LPCWSTR, DWORD);
    BOOLEAN   (WINAPI *CreateSymbolicLinkA)(LPCSTR, LPCSTR, DWORD);
    VOID      (WINAPI *RaiseFailFastException)(PEXCEPTION_RECORD, PCONTEXT, DWORD);
    LONG64    (WINAPI *InterlockedCompareExchange64)(LONG64, LONG64,LONG64);
    INT       (WINAPI *CompareStringOrdinal)(PWCHAR, INT, PWCHAR, INT, BOOL);
    INT       (WINAPI *CompareStringEx)(PWCHAR, DWORD,PWCHAR, int, PWCHAR, int, NLSVERSIONINFO*, PVOID, LPARAM);
} NATIVE_PROCS;

extern NATIVE_PROCS g_native;
extern BOOL g_fix_flags;

void InitializeCompat(HINSTANCE module);
FARPROC WINAPI GetProcAddress_Ext(HMODULE module, LPCSTR name);
HMODULE WINAPI LoadLibraryExW_XP(LPCWSTR name, HANDLE file, DWORD flags);
HMODULE WINAPI LoadLibraryExA_XP(LPCSTR name, HANDLE file, DWORD flags);
HANDLE WINAPI FindFirstFileExW_XP(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data,
    FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags);
HANDLE WINAPI FindFirstFileExA_XP(LPCSTR name, FINDEX_INFO_LEVELS level, LPVOID data,
    FINDEX_SEARCH_OPS op, LPVOID filter, DWORD flags);
BOOL WINAPI CreateProcessW_XP(LPCWSTR app, LPWSTR cmd, LPSECURITY_ATTRIBUTES proc_attr,
    LPSECURITY_ATTRIBUTES thread_attr, BOOL inherit, DWORD flags, LPVOID env, LPCWSTR dir,
    LPSTARTUPINFOW startup, LPPROCESS_INFORMATION info);
BOOL WINAPI CreateProcessA_XP(LPCSTR app, LPSTR cmd, LPSECURITY_ATTRIBUTES proc_attr,
    LPSECURITY_ATTRIBUTES thread_attr, BOOL inherit, DWORD flags, LPVOID env, LPCSTR dir,
    LPSTARTUPINFOA startup, LPPROCESS_INFORMATION info);
