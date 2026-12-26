#include "priv.h"

/***********************************************************************
 *           SleepConditionVariableCS   (kernelbase.@)
 */
BOOL WINAPI SleepConditionVariableCS_XP(CONDITION_VARIABLE* variable,
    CRITICAL_SECTION* crit, DWORD timeout)
{
    LARGE_INTEGER time;

    if (g_native.SleepConditionVariableCS)
        return g_native.SleepConditionVariableCS(variable, crit, timeout);

    return set_ntstatus(RtlpSleepConditionVariableCS(variable, crit, get_nt_timeout(&time, timeout)));
}


/***********************************************************************
 *           SleepConditionVariableSRW   (kernelbase.@)
 */
BOOL WINAPI SleepConditionVariableSRW_XP(RTL_CONDITION_VARIABLE* variable,
    RTL_SRWLOCK* lock, DWORD timeout, ULONG flags)
{
    LARGE_INTEGER time;

    if (g_native.SleepConditionVariableSRW)
        return g_native.SleepConditionVariableSRW(variable, lock, timeout, flags);

    /* Like Windows, reject unknown flags before touching the lock */
    if (flags & ~CONDITION_VARIABLE_LOCKMODE_SHARED)
        return set_ntstatus(STATUS_INVALID_PARAMETER_4);

    return set_ntstatus(RtlpSleepConditionVariableSRW(variable, lock,
        get_nt_timeout(&time, timeout), flags));
}
