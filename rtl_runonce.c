#include "priv.h"

/* Vista and later accept a NULL keyed event handle and fall back to a global
 * keyed event, but XP requires a real handle. */
static HANDLE keyed_event;

BOOL InitializeRunOnce(void)
{
    return !NtCreateKeyedEvent(&keyed_event, KEYEDEVENT_ALL_ACCESS, NULL, 0);
}

/* Called when the library is unloaded with FreeLibrary */
void CleanupRunOnce(void)
{
    if (keyed_event)
    {
        NtClose(keyed_event);
        keyed_event = NULL;
    }
}

/******************************************************************
 *              RtlRunOnceInitialize (NTDLL.@)
 */
void WINAPI RtlpRunOnceInitialize(RTL_RUN_ONCE* once)
{
    if (g_native.InitOnceInitialize) { g_native.InitOnceInitialize(once); return; }
    once->Ptr = NULL;
}

/******************************************************************
 *              RtlRunOnceBeginInitialize (NTDLL.@)
 */
DWORD WINAPI RtlpRunOnceBeginInitialize(RTL_RUN_ONCE* once, ULONG flags, void** context)
{
    if (flags & RTL_RUN_ONCE_CHECK_ONLY)
    {
        ULONG_PTR val = (ULONG_PTR)ReadPointerAcquire(&once->Ptr);

        if (flags & RTL_RUN_ONCE_ASYNC) return STATUS_INVALID_PARAMETER;
        if ((val & 3) != 2) return STATUS_UNSUCCESSFUL;
        if (context) *context = (void*)(val & ~3);
        return STATUS_SUCCESS;
    }

    for (;;)
    {
        ULONG_PTR next, val = (ULONG_PTR)ReadPointerAcquire(&once->Ptr);

        switch (val & 3)
        {
        case 0:  /* first time */
            if (!InterlockedCompareExchangePointer(&once->Ptr,
                (flags & RTL_RUN_ONCE_ASYNC) ? (void*)3 : (void*)1, 0))
                return STATUS_PENDING;
            break;

        case 1:  /* in progress, wait */
            if (flags & RTL_RUN_ONCE_ASYNC) return STATUS_INVALID_PARAMETER;
            next = val & ~3;
            if (InterlockedCompareExchangePointer(&once->Ptr, (void*)((ULONG_PTR)&next | 1),
                (void*)val) == (void*)val)
                NtWaitForKeyedEvent(keyed_event, &next, FALSE, NULL);
            break;

        case 2:  /* done */
            if (context) *context = (void*)(val & ~3);
            return STATUS_SUCCESS;

        case 3:  /* in progress, async */
            if (!(flags & RTL_RUN_ONCE_ASYNC)) return STATUS_INVALID_PARAMETER;
            return STATUS_PENDING;
        }
    }
}

/******************************************************************
 *              RtlRunOnceComplete (NTDLL.@)
 */
DWORD WINAPI RtlpRunOnceComplete(RTL_RUN_ONCE* once, ULONG flags, void* context)
{
    if ((ULONG_PTR)context & 3) return STATUS_INVALID_PARAMETER;

    if (flags & RTL_RUN_ONCE_INIT_FAILED)
    {
        if (context) return STATUS_INVALID_PARAMETER;
        if (flags & RTL_RUN_ONCE_ASYNC) return STATUS_INVALID_PARAMETER;
    }
    else context = (void*)((ULONG_PTR)context | 2);

    for (;;)
    {
        ULONG_PTR val = (ULONG_PTR)ReadPointerAcquire(&once->Ptr);

        switch (val & 3)
        {
        case 1:  /* in progress */
            if (InterlockedCompareExchangePointer(&once->Ptr, context, (void*)val) != (void*)val) break;
            val &= ~3;
            while (val)
            {
                ULONG_PTR next = *(ULONG_PTR*)val;
                NtReleaseKeyedEvent(keyed_event, (void*)val, FALSE, NULL);
                val = next;
            }
            return STATUS_SUCCESS;

        case 3:  /* in progress, async */
            if (!(flags & RTL_RUN_ONCE_ASYNC)) return STATUS_INVALID_PARAMETER;
            if (InterlockedCompareExchangePointer(&once->Ptr, context, (void*)val) != (void*)val) break;
            return STATUS_SUCCESS;

        default:
            return STATUS_UNSUCCESSFUL;
        }
    }
}

/******************************************************************
 *              RtlRunOnceExecuteOnce (NTDLL.@)
 */
DWORD WINAPI RtlpRunOnceExecuteOnce(RTL_RUN_ONCE* once, PRTL_RUN_ONCE_INIT_FN func,
    void* param, void** context)
{
    DWORD ret = RtlpRunOnceBeginInitialize(once, 0, context);

    if (ret != STATUS_PENDING) return ret;

    if (!func(once, param, context))
    {
        RtlpRunOnceComplete(once, RTL_RUN_ONCE_INIT_FAILED, NULL);
        return STATUS_UNSUCCESSFUL;
    }

    return RtlpRunOnceComplete(once, 0, context ? *context : NULL);
}
