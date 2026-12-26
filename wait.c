#include "priv.h"
#include "winelist.h"

/* RtlWaitOnAddress() and RtlWakeAddress*(), hereafter referred to as "Win32
 * futexes", offer futex-like semantics with a variable set of address sizes,
 * but are limited to a single process. They are also fair—the documentation
 * specifies this, and tests bear it out.
 *
 * On Windows they are implemented using NtAlertThreadByThreadId and
 * NtWaitForAlertByThreadId, which manipulate a single flag (similar to an
 * auto-reset event) per thread. This can be tested by attempting to wake a
 * thread waiting in RtlWaitOnAddress() via NtAlertThreadByThreadId.
 */

struct futex_entry
{
    struct list entry;
    const void* addr;
    DWORD tid;
};

struct futex_queue
{
    struct list queue;
    LONG lock;
};

static struct futex_queue futex_queues[256];

static struct futex_queue* get_futex_queue(const void* addr)
{
    ULONG_PTR val = (ULONG_PTR)addr;

    return &futex_queues[(val >> 4) % ARRAYSIZE(futex_queues)];
}

static void spin_lock(LONG* lock)
{
    unsigned int spins = 0;

    /* On a single processor the owner can only release the lock once the
     * spinning thread gives up the CPU, even if the owner has a lower priority. */
    while (InterlockedCompareExchange(lock, -1, 0))
    {
        if (++spins < 1000)
            YieldProcessor();
        else
            SwitchToThread();
    }
}

static void spin_unlock(LONG* lock)
{
    InterlockedExchange(lock, 0);
}

static BOOL compare_addr(const void* addr, const void* cmp, SIZE_T size)
{
    switch (size)
    {
    case 1:
        return (*(const UCHAR*)addr == *(const UCHAR*)cmp);
    case 2:
        return (*(const USHORT*)addr == *(const USHORT*)cmp);
    case 4:
        return (*(const ULONG*)addr == *(const ULONG*)cmp);
    case 8:
        return (*(const ULONG64*)addr == *(const ULONG64*)cmp);
    }

    return FALSE;
}

/***********************************************************************
 *           RtlWaitOnAddress   (NTDLL.@)
 */
NTSTATUS WINAPI RtlpWaitOnAddress(const void* addr, const void* cmp, SIZE_T size, const LARGE_INTEGER* timeout)
{
    struct futex_queue* queue = get_futex_queue(addr);
    struct futex_entry entry;
    NTSTATUS ret;

    if (size != 1 && size != 2 && size != 4 && size != 8)
        return STATUS_INVALID_PARAMETER;

    entry.addr = addr;
    entry.tid = GetCurrentThreadId();

    spin_lock(&queue->lock);

    /* Do the comparison inside of the spinlock, to reduce spurious wakeups. */

    if (!compare_addr(addr, cmp, size))
    {
        spin_unlock(&queue->lock);
        return STATUS_SUCCESS;
    }

    if (!queue->queue.next)
        list_init(&queue->queue);
    list_add_tail(&queue->queue, &entry.entry);

    spin_unlock(&queue->lock);

    ret = NtpWaitForAlertByThreadId(timeout);

    /* We may have already been removed by a call to RtlWakeAddressSingle() or RtlWakeAddressAll().
     * The lock must be taken even then: the waker may still be using the entry, which lives on our stack. */
    spin_lock(&queue->lock);
    if (entry.addr)
        list_remove(&entry.entry);
    spin_unlock(&queue->lock);

    if (ret == STATUS_ALERTED) ret = STATUS_SUCCESS;
    return ret;
}

/***********************************************************************
 *           RtlWakeAddressAll    (NTDLL.@)
 */
void WINAPI RtlpWakeAddressAll(const void* addr)
{
    struct futex_queue* queue = get_futex_queue(addr);
    struct futex_entry* entry, * next;
    unsigned int i, count = 0;
    HANDLE tids[256];

    if (!addr) return;

    spin_lock(&queue->lock);

    if (!queue->queue.next)
        list_init(&queue->queue);

    LIST_FOR_EACH_ENTRY_SAFE(entry, next, &queue->queue, struct futex_entry, entry)
    {
        if (entry->addr == addr)
        {
            entry->addr = NULL;
            list_remove(&entry->entry);
            if (count == ARRAYSIZE(tids))
            {
                for (i = 0; i < count; i++) NtpAlertThreadByThreadId(tids[i]);
                count = 0;
            }
            tids[count++] = ULongToHandle(entry->tid);
        }
    }

    /* Try not to make a system call while holding a spinlock (even if that can be responsible for spurious wake
     * up scenario). */
    spin_unlock(&queue->lock);
    for (i = 0; i < count; i++) NtpAlertThreadByThreadId(tids[i]);
}

/***********************************************************************
 *           RtlWakeAddressSingle (NTDLL.@)
 */
void WINAPI RtlpWakeAddressSingle(const void* addr)
{
    struct futex_queue* queue = get_futex_queue(addr);
    struct futex_entry* entry;
    DWORD tid = 0;

    if (!addr) return;

    spin_lock(&queue->lock);

    if (!queue->queue.next)
        list_init(&queue->queue);

    LIST_FOR_EACH_ENTRY(entry, &queue->queue, struct futex_entry, entry)
    {
        if (entry->addr == addr)
        {
            /* Try to buffer wakes, so that we don't make a system call while
             * holding a spinlock. */
            tid = entry->tid;

            /* Remove this entry from the queue, so that a simultaneous call to
             * RtlWakeAddressSingle() will not also wake it—two simultaneous
             * calls must wake at least two waiters if they exist. */
            entry->addr = NULL;
            list_remove(&entry->entry);
            break;
        }
    }

    spin_unlock(&queue->lock);

    if (tid) NtpAlertThreadByThreadId(ULongToHandle(tid));
}
