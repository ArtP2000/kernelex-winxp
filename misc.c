#include "priv.h"

typedef struct _KSYSTEM_TIME
{
    ULONG LowPart;
    LONG High1Time;
    LONG High2Time;
} KSYSTEM_TIME;

/* The part of KUSER_SHARED_DATA used here */
typedef struct _KUSER_SHARED_DATA
{
    ULONG TickCountLow;             /* +0x000 */
    ULONG TickCountMultiplier;      /* +0x004 */
    BYTE Reserved[0x318];
    KSYSTEM_TIME TickCount;         /* +0x320, XP SP2 and later */
} KUSER_SHARED_DATA;

C_ASSERT(FIELD_OFFSET(KUSER_SHARED_DATA, TickCount) == 0x320);

#define USER_SHARED_DATA ((const volatile KUSER_SHARED_DATA*)0x7FFE0000)

/***********************************************************************
 *           GetTickCount64   (kernelbase.@)
 */
ULONGLONG WINAPI GetTickCount64_XP(void)
{
    ULONG multiplier = USER_SHARED_DATA->TickCountMultiplier;
    ULONG low;
    LONG high;

    if (g_native.GetTickCount64) return g_native.GetTickCount64();

    /* The kernel writes High2Time, LowPart and High1Time in that order, so
     * read them in the opposite order and retry if an update was in progress. */
    do
    {
        high = USER_SHARED_DATA->TickCount.High1Time;
        low = USER_SHARED_DATA->TickCount.LowPart;
    } while (high != USER_SHARED_DATA->TickCount.High2Time);

    /* Kernels that don't maintain the 64-bit tick count leave it zero. Fall back
     * to the 32-bit interrupt count, which only wraps after about two years.
     * Int64Shr/ShllMod32 avoid the CRT helpers for 64-bit shifts on x86. */
    if (!high && !low)
        return Int64ShrlMod32(UInt32x32To64(USER_SHARED_DATA->TickCountLow, multiplier), 24);

    return Int64ShrlMod32(UInt32x32To64(low, multiplier), 24) + Int64ShllMod32(UInt32x32To64(high, multiplier), 8);
}

/***********************************************************************
 *           RaiseFailFastException   (kernelbase.@)
 */
DECLSPEC_NORETURN VOID WINAPI RaiseFailFastException_XP(PEXCEPTION_RECORD pExceptionRecord,
    PCONTEXT pContextRecord, DWORD dwFlags)
{
    EXCEPTION_RECORD ExceptionRecord;
    ULONG Response;
    PVOID ReturnAddress = _ReturnAddress();

    /* The native function never returns; if it somehow did, the fallback below runs */
    if (g_native.RaiseFailFastException)
        g_native.RaiseFailFastException(pExceptionRecord, pContextRecord, dwFlags);

    /* Windows 7 hands the exception record and the context over to WER. XP has no WER,
     * so the context is not needed and only the exception code is reported. */
    UNREFERENCED_PARAMETER(pContextRecord);

    if (pExceptionRecord == NULL)
    {
        memset(&ExceptionRecord, 0, sizeof(ExceptionRecord));
        ExceptionRecord.ExceptionCode = STATUS_FAIL_FAST_EXCEPTION;
        ExceptionRecord.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
        ExceptionRecord.ExceptionAddress = ReturnAddress;
        pExceptionRecord = &ExceptionRecord;
    }
    else
    {
        pExceptionRecord->ExceptionFlags |= EXCEPTION_NONCONTINUABLE;
        if (dwFlags & FAIL_FAST_GENERATE_EXCEPTION_ADDRESS)
            pExceptionRecord->ExceptionAddress = ReturnAddress;
    }

    if (!(dwFlags & FAIL_FAST_NO_HARD_ERROR_DLG))
        NtRaiseHardError(pExceptionRecord->ExceptionCode | HARDERROR_OVERRIDE_ERRORMODE, 0, 0, NULL,
            OptionOk, &Response);
    TerminateProcess(GetCurrentProcess(), pExceptionRecord->ExceptionCode);
    for (;;);
}

/***********************************************************************
 *           BaseSetLastNTError   (kernel32.@)
 */
DWORD WINAPI BaseSetLastNTError(NTSTATUS NtStatus)
{
    DWORD dwWin32Error = RtlNtStatusToDosError(NtStatus);

    RtlSetLastWin32Error(dwWin32Error);
    return dwWin32Error;
}
