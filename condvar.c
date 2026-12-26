#include "priv.h"

/***********************************************************************
 *           RtlInitializeConditionVariable   (NTDLL.@)
 *
 * Initializes the condition variable with NULL.
 *
 * PARAMS
 *  variable [O] condition variable
 *
 * RETURNS
 *  Nothing.
 */
void WINAPI RtlpInitializeConditionVariable(RTL_CONDITION_VARIABLE* variable)
{
    if (g_native.InitializeConditionVariable) { g_native.InitializeConditionVariable(variable); return; }
    variable->Ptr = NULL;
}

/***********************************************************************
 *           RtlWakeConditionVariable   (NTDLL.@)
 *
 * Wakes up one thread waiting on the condition variable.
 *
 * PARAMS
 *  variable [I/O] condition variable to wake up.
 *
 * RETURNS
 *  Nothing.
 *
 * NOTES
 *  The calling thread does not have to own any lock in order to call
 *  this function.
 */
void WINAPI RtlpWakeConditionVariable(RTL_CONDITION_VARIABLE* variable)
{
    if (g_native.WakeConditionVariable) { g_native.WakeConditionVariable(variable); return; }
    InterlockedIncrement((LONG*)&variable->Ptr);
    RtlpWakeAddressSingle(variable);
}

/***********************************************************************
 *           RtlWakeAllConditionVariable   (NTDLL.@)
 *
 * See WakeConditionVariable, wakes up all waiting threads.
 */
void WINAPI RtlpWakeAllConditionVariable(RTL_CONDITION_VARIABLE* variable)
{
    if (g_native.WakeAllConditionVariable) { g_native.WakeAllConditionVariable(variable); return; }
    InterlockedIncrement((LONG*)&variable->Ptr);
    RtlpWakeAddressAll(variable);
}

/***********************************************************************
 *           RtlSleepConditionVariableCS   (NTDLL.@)
 *
 * Atomically releases the critical section and suspends the thread,
 * waiting for a Wake(All)ConditionVariable event. Afterwards it enters
 * the critical section again and returns.
 *
 * PARAMS
 *  variable  [I/O] condition variable
 *  crit      [I/O] critical section to leave temporarily
 *  timeout   [I]   timeout
 *
 * RETURNS
 *  see RtlpWaitOnAddress for all possible return values.
 */
NTSTATUS WINAPI RtlpSleepConditionVariableCS(RTL_CONDITION_VARIABLE* variable, RTL_CRITICAL_SECTION* crit,
    const LARGE_INTEGER* timeout)
{
    int value = *(int*)&variable->Ptr;
    NTSTATUS status;

    RtlLeaveCriticalSection(crit);
    status = RtlpWaitOnAddress(&variable->Ptr, &value, sizeof(value), timeout);
    RtlEnterCriticalSection(crit);
    return status;
}

/***********************************************************************
 *           RtlSleepConditionVariableSRW   (NTDLL.@)
 *
 * Atomically releases the SRWLock and suspends the thread,
 * waiting for a Wake(All)ConditionVariable event. Afterwards it enters
 * the SRWLock again with the same access rights and returns.
 *
 * PARAMS
 *  variable  [I/O] condition variable
 *  lock      [I/O] SRWLock to leave temporarily
 *  timeout   [I]   timeout
 *  flags     [I]   type of the current lock (exclusive / shared)
 *
 * RETURNS
 *  see RtlpWaitOnAddress for all possible return values.
 *
 * NOTES
 *  the behaviour is undefined if the thread doesn't own the lock.
 */
NTSTATUS WINAPI RtlpSleepConditionVariableSRW(RTL_CONDITION_VARIABLE* variable, RTL_SRWLOCK* lock,
    const LARGE_INTEGER* timeout, ULONG flags)
{
    int value = *(int*)&variable->Ptr;
    NTSTATUS status;

    if (flags & RTL_CONDITION_VARIABLE_LOCKMODE_SHARED)
        RtlpReleaseSRWLockShared(lock);
    else
        RtlpReleaseSRWLockExclusive(lock);

    status = RtlpWaitOnAddress(&variable->Ptr, &value, sizeof(value), timeout);

    if (flags & RTL_CONDITION_VARIABLE_LOCKMODE_SHARED)
        RtlpAcquireSRWLockShared(lock);
    else
        RtlpAcquireSRWLockExclusive(lock);
    return status;
}
