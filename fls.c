#include "priv.h"
#include "winelist.h"

/*
 * Fiber Local Storage
 *
 * Based on xpext (https://github.com/zeroclear/xpext, xpext_ver4/nk_fiber.cpp),
 * which reimplements the Windows 7 code on top of XP.
 *
 * Overview (from xpext):
 *
 * Similar to TLS, fibers have their own local storage mechanism, Fiber Local
 * Storage (FLS). Consider several fibers sharing one fiber routine, each of
 * which has to remember its own ID. The routine calls dozens of functions that
 * all need the ID of the current fiber, and passing it around as a parameter
 * gets old fast. What is needed is storage with global scope that is still
 * independent for every fiber, which is exactly what FLS provides.
 *
 * A process can use at most 128 FLS slots, shared by all fibers, and slot 0 is
 * reserved. Once the slots are used up, no more can be allocated. Memory for
 * all 128 slots is allocated separately for every fiber, which guarantees that
 * every fiber sees its own values (the memory is actually allocated the first
 * time FlsAlloc or FlsSetValue needs it). FlsAlloc looks for a free slot,
 * marks it as used and returns its index. From then on every fiber can use
 * that index to find the matching slot in its own FLS memory.
 *
 * Once the FLS memory is allocated, all 128 slots could in fact be accessed
 * freely, even without allocating an index. Programs must not rely on such
 * implementation details, though, and should only use the slots they own.
 *
 * Normally a function releases its resources before it returns, but fibers
 * have many unpredictable cases: DeleteFiber may delete the running fiber, the
 * thread may exit, or the fiber may be busy switching and never get a chance
 * to clean up. To give FLS a chance to release resources, FlsAlloc accepts a
 * callback, which is invoked by FlsFree, DeleteFiber and thread exit. That way
 * all the cleanup code can live in the callback, and resources are released
 * whether or not the fiber exits normally.
 *
 * FlsFree calls the callback for the freed index of every fiber (a list of all
 * allocated FLS blocks is kept for this purpose). Thread exit calls the
 * callbacks for every index of the exiting fiber. As a special case, a slot
 * whose value is NULL is treated as empty and its callback is not called.
 *
 * Differences from xpext:
 *
 *  - xpext stores the FLS state in parts of the TEB and the PEB that are
 *    unused on XP (TEB+0xFB8, PEB+0x20C..0x22C, where Windows 7 keeps them).
 *    Here the process-wide state lives in globals of this module and the
 *    per-thread FLS block is referenced from a regular TLS slot, so no
 *    undocumented memory is touched and the code works on every Windows
 *    version and architecture.
 *  - XP's ExitThread neither calls the FLS callbacks nor frees the FLS memory.
 *    xpext only handles this for threads that exit through its own fiber
 *    functions; here DLL_THREAD_DETACH does it for every thread. Threads killed
 *    with TerminateThread still leak their FLS block, and unlike Windows 7 the
 *    callbacks are not called for the thread that calls ExitProcess (by the time
 *    this module is notified, the modules owning the callbacks may already have
 *    been shut down).
 *  - The fiber functions are not replaced, so the FLS block belongs to the
 *    thread: all fibers running on a thread share the same values.
 */

#define FLS_MAX_SLOT    128

typedef struct _FLS_DATA_INFO
{
    struct list FlsLink;
    PVOID FlsSlot[FLS_MAX_SLOT];
} FLS_DATA_INFO;

typedef struct _FLS_CALLBACK_INFO
{
    PFLS_CALLBACK_FUNCTION CallbackFunc;
    RTL_SRWLOCK FlsCbLock;
} FLS_CALLBACK_INFO;

/* Process-wide state, protected by fls_lock. */
static RTL_SRWLOCK fls_lock = RTL_SRWLOCK_INIT;
static FLS_CALLBACK_INFO fls_callbacks[FLS_MAX_SLOT];
static struct list fls_list = LIST_INIT(fls_list);
static LONG fls_bitmap[FLS_MAX_SLOT / 32] = { 1 };    /* slot 0 is reserved */
static ULONG fls_high_index;

/* TLS slot pointing to the FLS block of the current thread. */
static DWORD fls_tls_index = TLS_OUT_OF_INDEXES;

static FLS_DATA_INFO* get_fls_data(void)
{
    /* TlsGetValue resets the last error, FLS functions shouldn't. */
    DWORD error = GetLastError();
    FLS_DATA_INFO* data = TlsGetValue(fls_tls_index);

    SetLastError(error);
    return data;
}

/* Allocates the FLS block of the current thread and links it into the process list. */
static FLS_DATA_INFO* alloc_fls_data(void)
{
    FLS_DATA_INFO* data = heap_alloc_zero(sizeof(*data));

    if (!data) return NULL;

    TlsSetValue(fls_tls_index, data);
    RtlpAcquireSRWLockExclusive(&fls_lock);
    list_add_tail(&fls_list, &data->FlsLink);
    RtlpReleaseSRWLockExclusive(&fls_lock);
    return data;
}

/* Calls the callbacks for all slots of an FLS block and unlinks it from the process list. */
static void process_fls_data(FLS_DATA_INFO* data)
{
    ULONG index, high_index = fls_high_index;

    for (index = 1; index <= high_index; index++)
    {
        PFLS_CALLBACK_FUNCTION callback;

        if (!data->FlsSlot[index]) continue;

        RtlpAcquireSRWLockShared(&fls_callbacks[index].FlsCbLock);
        callback = fls_callbacks[index].CallbackFunc;
        if (callback && data->FlsSlot[index])
        {
            callback(data->FlsSlot[index]);
            data->FlsSlot[index] = NULL;
        }
        RtlpReleaseSRWLockShared(&fls_callbacks[index].FlsCbLock);
    }

    RtlpAcquireSRWLockExclusive(&fls_lock);
    list_remove(&data->FlsLink);
    RtlpReleaseSRWLockExclusive(&fls_lock);
}

BOOL InitializeFls(void)
{
    fls_tls_index = TlsAlloc();
    return fls_tls_index != TLS_OUT_OF_INDEXES;
}

/* Called from DLL_THREAD_DETACH; this is what RtlExitUserThread does on Windows 7. */
void CleanupFlsThread(void)
{
    FLS_DATA_INFO* data = get_fls_data();

    if (!data) return;

    process_fls_data(data);
    TlsSetValue(fls_tls_index, NULL);
    heap_free(data);
}

/* Called when the library is unloaded with FreeLibrary. The modules that
 * registered callbacks are already gone, so only the memory is released. */
void CleanupFls(void)
{
    FLS_DATA_INFO *data, *next;

    LIST_FOR_EACH_ENTRY_SAFE(data, next, &fls_list, FLS_DATA_INFO, FlsLink)
        heap_free(data);
    list_init(&fls_list);

    if (fls_tls_index != TLS_OUT_OF_INDEXES)
    {
        TlsFree(fls_tls_index);
        fls_tls_index = TLS_OUT_OF_INDEXES;
    }
}

/***********************************************************************
 *           RtlFlsAlloc   (NTDLL.@)
 */
NTSTATUS WINAPI RtlpFlsAlloc(PFLS_CALLBACK_FUNCTION callback, ULONG* index_out)
{
    FLS_DATA_INFO* data = get_fls_data();
    NTSTATUS status = STATUS_NO_MEMORY;
    ULONG index;

    if (!data && !(data = alloc_fls_data()))
        return STATUS_NO_MEMORY;

    RtlpAcquireSRWLockExclusive(&fls_lock);
    for (index = 1; index < FLS_MAX_SLOT; index++)
    {
        if (!_bittestandset(&fls_bitmap[index / 32], index % 32))
        {
            fls_callbacks[index].CallbackFunc = callback;
            data->FlsSlot[index] = NULL;
            if (index > fls_high_index)
                fls_high_index = index;
            *index_out = index;
            status = STATUS_SUCCESS;
            break;
        }
    }
    RtlpReleaseSRWLockExclusive(&fls_lock);

    return status;
}

/***********************************************************************
 *           RtlFlsFree   (NTDLL.@)
 */
NTSTATUS WINAPI RtlpFlsFree(ULONG index)
{
    BOOLEAN in_use;

    if (!index || index >= FLS_MAX_SLOT)
        return STATUS_INVALID_PARAMETER;

    RtlpAcquireSRWLockExclusive(&fls_lock);
    in_use = _bittestandreset(&fls_bitmap[index / 32], index % 32);
    if (in_use)
    {
        PFLS_CALLBACK_FUNCTION callback = fls_callbacks[index].CallbackFunc;
        FLS_DATA_INFO* data;

        /* Call the callback for this slot of every FLS block in the process. */
        RtlpAcquireSRWLockExclusive(&fls_callbacks[index].FlsCbLock);
        LIST_FOR_EACH_ENTRY(data, &fls_list, FLS_DATA_INFO, FlsLink)
        {
            if (callback && data->FlsSlot[index])
                callback(data->FlsSlot[index]);
            data->FlsSlot[index] = NULL;
        }
        fls_callbacks[index].CallbackFunc = NULL;
        RtlpReleaseSRWLockExclusive(&fls_callbacks[index].FlsCbLock);
    }
    RtlpReleaseSRWLockExclusive(&fls_lock);

    return in_use ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

/***********************************************************************
 *           FlsAlloc   (kernelbase.@)
 */
DWORD WINAPI FlsAlloc_XP(PFLS_CALLBACK_FUNCTION lpCallback)
{
    ULONG index;
    NTSTATUS status;

    if (g_native.FlsAlloc) return g_native.FlsAlloc(lpCallback);

    status = RtlpFlsAlloc(lpCallback, &index);

    if (!NT_SUCCESS(status))
    {
        BaseSetLastNTError(status);
        return FLS_OUT_OF_INDEXES;
    }
    return index;
}

/***********************************************************************
 *           FlsFree   (kernelbase.@)
 */
BOOL WINAPI FlsFree_XP(DWORD dwFlsIndex)
{
    if (g_native.FlsFree) return g_native.FlsFree(dwFlsIndex);
    return set_ntstatus(RtlpFlsFree(dwFlsIndex));
}

/***********************************************************************
 *           FlsGetValue   (kernelbase.@)
 */
PVOID WINAPI FlsGetValue_XP(DWORD dwFlsIndex)
{
    FLS_DATA_INFO* data;

    if (g_native.FlsGetValue) return g_native.FlsGetValue(dwFlsIndex);

    data = get_fls_data();
    if (!dwFlsIndex || dwFlsIndex >= FLS_MAX_SLOT || !data)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    SetLastError(ERROR_SUCCESS);
    return data->FlsSlot[dwFlsIndex];
}

/***********************************************************************
 *           FlsSetValue   (kernelbase.@)
 */
BOOL WINAPI FlsSetValue_XP(DWORD dwFlsIndex, PVOID lpFlsData)
{
    FLS_DATA_INFO* data;

    if (g_native.FlsSetValue) return g_native.FlsSetValue(dwFlsIndex, lpFlsData);

    if (!dwFlsIndex || dwFlsIndex >= FLS_MAX_SLOT)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    /* The FLS block of the thread is allocated on first use. */
    if (!(data = get_fls_data()) && !(data = alloc_fls_data()))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    data->FlsSlot[dwFlsIndex] = lpFlsData;
    return TRUE;
}
