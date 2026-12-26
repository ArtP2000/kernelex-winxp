#include "priv.h"

/***********************************************************************
 *           InitializeCriticalSectionEx   (kernelbase.@)
 */
BOOL WINAPI InitializeCriticalSectionEx_XP(LPCRITICAL_SECTION lpCriticalSection, DWORD dwSpinCount, DWORD Flags)
{
    NTSTATUS Status = STATUS_SUCCESS;

    if (g_native.InitializeCriticalSectionEx)
        return g_native.InitializeCriticalSectionEx(lpCriticalSection, dwSpinCount, Flags);

    if (Flags & RTL_CRITICAL_SECTION_FLAG_RESERVED)
        Status = STATUS_INVALID_PARAMETER_3;
    if (dwSpinCount & 0xFF000000)    /* dwSpinCount > 0x00FFFFFF */
        Status = STATUS_INVALID_PARAMETER_2;

    if (NT_SUCCESS(Status))
    {
        if (Flags & RTL_CRITICAL_SECTION_FLAG_DYNAMIC_SPIN)
            dwSpinCount &= 0x00FFFFFF;
        else
            dwSpinCount = 2000;

        /* RTL_CRITICAL_SECTION_FLAG_STATIC_INIT makes Windows return without initializing anything,
         * and RTL_CRITICAL_SECTION_FLAG_NO_DEBUG_INFO skips allocating the DebugInfo block.
         * It is not known whether XP copes with either behavior, so to be safe both flags are ignored. */
        Status = RtlInitializeCriticalSectionAndSpinCount(lpCriticalSection, dwSpinCount);
    }

    if (NT_SUCCESS(Status))
        return TRUE;
    BaseSetLastNTError(Status);
    return FALSE;
}
