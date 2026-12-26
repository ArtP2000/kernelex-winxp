#include "priv.h"

/***********************************************************************
 *           InitOnceBeginInitialize    (kernelbase.@)
 */
BOOL WINAPI InitOnceBeginInitialize_XP(INIT_ONCE* once, DWORD flags,
    BOOL* pending, void** context)
{
    NTSTATUS status;

    if (g_native.InitOnceBeginInitialize)
        return g_native.InitOnceBeginInitialize(once, flags, pending, context);

    status = RtlpRunOnceBeginInitialize(once, flags, context);
    if (status >= 0) *pending = (status == STATUS_PENDING);
    else SetLastError(RtlNtStatusToDosError(status));
    return status >= 0;
}


/***********************************************************************
 *           InitOnceComplete    (kernelbase.@)
 */
BOOL WINAPI InitOnceComplete_XP(INIT_ONCE* once, DWORD flags, void* context)
{
    if (g_native.InitOnceComplete)
        return g_native.InitOnceComplete(once, flags, context);

    return set_ntstatus(RtlpRunOnceComplete(once, flags, context));
}


/***********************************************************************
 *           InitOnceExecuteOnce    (kernelbase.@)
 */
BOOL WINAPI InitOnceExecuteOnce_XP(INIT_ONCE* once, PINIT_ONCE_FN func,
    void* param, void** context)
{
    if (g_native.InitOnceExecuteOnce)
        return g_native.InitOnceExecuteOnce(once, func, param, context);

    return !RtlpRunOnceExecuteOnce(once, (PRTL_RUN_ONCE_INIT_FN)func, param, context);
}
