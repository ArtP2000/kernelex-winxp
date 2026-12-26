#include "priv.h"

struct srw_lock
{
    /* bit 0 - if the lock is held exclusive. bit 1.. - number of exclusive waiters. */
    short exclusive_waiters;

    /* Number of owners.
     *
     * Sadly Windows has no equivalent to FUTEX_WAIT_BITSET, so in order to wake
     * up *only* exclusive or *only* shared waiters (and thus avoid spurious
     * wakeups), we need to wait on two different addresses.
     * RtlAcquireSRWLockShared() needs to know the values of "exclusive_waiters"
     * and "owners", but RtlAcquireSRWLockExclusive() only needs to know the
     * value of "owners", so the former can wait on the entire structure, and
     * the latter waits only on the "owners" member. Note then that "owners"
     * must not be the first element in the structure.
     */
    unsigned short owners;
};
C_ASSERT(sizeof(struct srw_lock) == 4);

/***********************************************************************
 *              RtlInitializeSRWLock (NTDLL.@)
 *
 * NOTES
 *  Please note that SRWLocks do not keep track of the owner of a lock.
 *  It doesn't make any difference which thread for example unlocks an
 *  SRWLock (see corresponding tests). This implementation waits on two
 *  different addresses with RtlpWaitOnAddress (one for the exclusive
 *  waiters and one for the shared waiters) and is limited to 2^15-1
 *  waiting threads.
 */
void WINAPI RtlpInitializeSRWLock(RTL_SRWLOCK* lock)
{
    if (g_native.InitializeSRWLock) { g_native.InitializeSRWLock(lock); return; }
    lock->Ptr = NULL;
}

/***********************************************************************
 *              RtlAcquireSRWLockExclusive (NTDLL.@)
 *
 * NOTES
 *  Unlike RtlAcquireResourceExclusive this function doesn't allow
 *  nested calls from the same thread. "Upgrading" a shared access lock
 *  to an exclusive access lock also doesn't seem to be supported.
 */
void WINAPI RtlpAcquireSRWLockExclusive(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };

    if (g_native.AcquireSRWLockExclusive) { g_native.AcquireSRWLockExclusive(lock); return; }

    InterlockedExchangeAdd16(&u.s->exclusive_waiters, 2);

    for (;;)
    {
        union { struct srw_lock s; LONG l; } old, new;
        BOOL wait;

        do
        {
            old.s = *u.s;
            new.s = old.s;

            if (!old.s.owners)
            {
                /* Not locked exclusive or shared. We can try to grab it. */
                new.s.owners = 1;
                new.s.exclusive_waiters -= 2;
                new.s.exclusive_waiters |= 1;
                wait = FALSE;
            }
            else
            {
                wait = TRUE;
            }
        } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

        if (!wait) return;
        RtlpWaitOnAddress(&u.s->owners, &new.s.owners, sizeof(short), NULL);
    }
}

/***********************************************************************
 *              RtlAcquireSRWLockShared (NTDLL.@)
 *
 * NOTES
 *   Do not call this function recursively - it will only succeed when
 *   there are no threads waiting for an exclusive lock!
 */
void WINAPI RtlpAcquireSRWLockShared(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };

    if (g_native.AcquireSRWLockShared) { g_native.AcquireSRWLockShared(lock); return; }

    for (;;)
    {
        union { struct srw_lock s; LONG l; } old, new;
        BOOL wait;

        do
        {
            old.s = *u.s;
            new = old;

            if (!old.s.exclusive_waiters)
            {
                /* Not locked exclusive, and no exclusive waiters.
                 * We can try to grab it. */
                ++new.s.owners;
                wait = FALSE;
            }
            else
            {
                wait = TRUE;
            }
        } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

        if (!wait) return;
        RtlpWaitOnAddress(u.s, &new.s, sizeof(struct srw_lock), NULL);
    }
}

/***********************************************************************
 *              RtlReleaseSRWLockExclusive (NTDLL.@)
 */
void WINAPI RtlpReleaseSRWLockExclusive(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };
    union { struct srw_lock s; LONG l; } old, new;

    if (g_native.ReleaseSRWLockExclusive) { g_native.ReleaseSRWLockExclusive(lock); return; }

    do
    {
        old.s = *u.s;
        new = old;

        if (!(old.s.exclusive_waiters & 1)) ERR("Lock %p is not owned exclusive!\n", lock);

        new.s.owners = 0;
        new.s.exclusive_waiters &= ~1;
    } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

    if (new.s.exclusive_waiters)
        RtlpWakeAddressSingle(&u.s->owners);
    else
        RtlpWakeAddressAll(u.s);
}

/***********************************************************************
 *              RtlReleaseSRWLockShared (NTDLL.@)
 */
void WINAPI RtlpReleaseSRWLockShared(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };
    union { struct srw_lock s; LONG l; } old, new;

    if (g_native.ReleaseSRWLockShared) { g_native.ReleaseSRWLockShared(lock); return; }

    do
    {
        old.s = *u.s;
        new = old;

        if (old.s.exclusive_waiters & 1) ERR("Lock %p is owned exclusive!\n", lock);
        else if (!old.s.owners) ERR("Lock %p is not owned shared!\n", lock);

        --new.s.owners;
    } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

    if (!new.s.owners)
        RtlpWakeAddressSingle(&u.s->owners);
}

/***********************************************************************
 *              RtlTryAcquireSRWLockExclusive (NTDLL.@)
 *
 * NOTES
 *  Similarly to AcquireSRWLockExclusive, recursive calls are not allowed
 *  and will fail with a FALSE return value.
 */
BOOLEAN WINAPI RtlpTryAcquireSRWLockExclusive(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };
    union { struct srw_lock s; LONG l; } old, new;
    BOOLEAN ret;

    if (g_native.TryAcquireSRWLockExclusive) return g_native.TryAcquireSRWLockExclusive(lock);

    do
    {
        old.s = *u.s;
        new.s = old.s;

        if (!old.s.owners)
        {
            /* Not locked exclusive or shared. We can try to grab it. */
            new.s.owners = 1;
            new.s.exclusive_waiters |= 1;
            ret = TRUE;
        }
        else
        {
            ret = FALSE;
        }
    } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

    return ret;
}

/***********************************************************************
 *              RtlTryAcquireSRWLockShared (NTDLL.@)
 */
BOOLEAN WINAPI RtlpTryAcquireSRWLockShared(RTL_SRWLOCK* lock)
{
    union { RTL_SRWLOCK* rtl; struct srw_lock* s; LONG* l; } u = { lock };
    union { struct srw_lock s; LONG l; } old, new;
    BOOLEAN ret;

    if (g_native.TryAcquireSRWLockShared) return g_native.TryAcquireSRWLockShared(lock);

    do
    {
        old.s = *u.s;
        new.s = old.s;

        if (!old.s.exclusive_waiters)
        {
            /* Not locked exclusive, and no exclusive waiters.
             * We can try to grab it. */
            ++new.s.owners;
            ret = TRUE;
        }
        else
        {
            ret = FALSE;
        }
    } while (InterlockedCompareExchange(u.l, new.l, old.l) != old.l);

    return ret;
}
