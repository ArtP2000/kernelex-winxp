#include "priv.h"

/* Emulation of the Windows 8 thread alerts (NtAlertThreadByThreadId and
 * NtWaitForAlertByThreadId) with one auto-reset event per thread id. The
 * events are created on first use and reused when a thread id is recycled. */

#define TID_ALERT_BLOCK_SIZE (65536 / sizeof(HANDLE))
static HANDLE* tid_alert_blocks[4096];

static HANDLE get_tid_alert_event(HANDLE tid)
{
    ULONG idx = HandleToULong(tid) / 4;
    ULONG block_idx = idx / TID_ALERT_BLOCK_SIZE;
    HANDLE* entry;

    if (block_idx >= ARRAYSIZE(tid_alert_blocks))
        return NULL;

    if (!tid_alert_blocks[block_idx])
    {
        void* block = VirtualAlloc(NULL, TID_ALERT_BLOCK_SIZE * sizeof(HANDLE), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!block) return NULL;

        if (InterlockedCompareExchangePointer((void**)&tid_alert_blocks[block_idx], block, NULL))
            VirtualFree(block, 0, MEM_RELEASE);
    }

    entry = &tid_alert_blocks[block_idx][idx % TID_ALERT_BLOCK_SIZE];
    if (!*entry)
    {
        HANDLE event;

        if (NtCreateEvent(&event, EVENT_ALL_ACCESS, NULL, SynchronizationEvent, FALSE))
            return NULL;

        if (InterlockedCompareExchangePointer(entry, event, NULL))
            NtClose(event);
    }
    return *entry;
}

NTSTATUS NTAPI NtpAlertThreadByThreadId(HANDLE tid)
{
    HANDLE event = get_tid_alert_event(tid);

    if (!event) return STATUS_INVALID_CID;
    return NtSetEvent(event, NULL);
}

NTSTATUS NTAPI NtpWaitForAlertByThreadId(const LARGE_INTEGER* timeout)
{
    HANDLE event = get_tid_alert_event(ULongToHandle(GetCurrentThreadId()));
    NTSTATUS status;

    if (!event) return STATUS_INVALID_CID;

    status = NtWaitForSingleObject(event, FALSE, (LARGE_INTEGER*)timeout);
    return status == STATUS_WAIT_0 ? STATUS_ALERTED : status;
}

/* Called when the library is unloaded with FreeLibrary */
void CleanupAlertEvents(void)
{
    ULONG i, j;

    for (i = 0; i < ARRAYSIZE(tid_alert_blocks); i++)
    {
        if (!tid_alert_blocks[i]) continue;

        for (j = 0; j < TID_ALERT_BLOCK_SIZE; j++)
            if (tid_alert_blocks[i][j]) NtClose(tid_alert_blocks[i][j]);

        VirtualFree(tid_alert_blocks[i], 0, MEM_RELEASE);
        tid_alert_blocks[i] = NULL;
    }
}
