#include "test.h"

static ULONGLONG (WINAPI *pGetTickCount64)(void);
static BOOL (WINAPI *pInitOnceExecuteOnce)(PINIT_ONCE, PINIT_ONCE_FN, PVOID, LPVOID*);
static BOOL (WINAPI *pInitOnceBeginInitialize)(LPINIT_ONCE, DWORD, PBOOL, LPVOID*);
static BOOL (WINAPI *pInitOnceComplete)(LPINIT_ONCE, DWORD, LPVOID);
static void (WINAPI *pAcquireSRWLockExclusive)(PSRWLOCK);
static void (WINAPI *pReleaseSRWLockExclusive)(PSRWLOCK);
static void (WINAPI *pAcquireSRWLockShared)(PSRWLOCK);
static void (WINAPI *pReleaseSRWLockShared)(PSRWLOCK);
static BOOLEAN (WINAPI *pTryAcquireSRWLockExclusive)(PSRWLOCK);
static BOOLEAN (WINAPI *pTryAcquireSRWLockShared)(PSRWLOCK);
static BOOL (WINAPI *pSleepConditionVariableSRW)(PCONDITION_VARIABLE, PSRWLOCK, DWORD, ULONG);
static BOOL (WINAPI *pSleepConditionVariableCS)(PCONDITION_VARIABLE, PCRITICAL_SECTION, DWORD);
static void (WINAPI *pWakeConditionVariable)(PCONDITION_VARIABLE);
static void (WINAPI *pWakeAllConditionVariable)(PCONDITION_VARIABLE);
static BOOL (WINAPI *pInitializeCriticalSectionEx)(LPCRITICAL_SECTION, DWORD, DWORD);

static void load_procs(void)
{
    KERNELEX_PROC(pGetTickCount64, "GetTickCount64");
    KERNELEX_PROC(pInitOnceExecuteOnce, "InitOnceExecuteOnce");
    KERNELEX_PROC(pInitOnceBeginInitialize, "InitOnceBeginInitialize");
    KERNELEX_PROC(pInitOnceComplete, "InitOnceComplete");
    KERNELEX_PROC(pAcquireSRWLockExclusive, "AcquireSRWLockExclusive");
    KERNELEX_PROC(pReleaseSRWLockExclusive, "ReleaseSRWLockExclusive");
    KERNELEX_PROC(pAcquireSRWLockShared, "AcquireSRWLockShared");
    KERNELEX_PROC(pReleaseSRWLockShared, "ReleaseSRWLockShared");
    KERNELEX_PROC(pTryAcquireSRWLockExclusive, "TryAcquireSRWLockExclusive");
    KERNELEX_PROC(pTryAcquireSRWLockShared, "TryAcquireSRWLockShared");
    KERNELEX_PROC(pSleepConditionVariableSRW, "SleepConditionVariableSRW");
    KERNELEX_PROC(pSleepConditionVariableCS, "SleepConditionVariableCS");
    KERNELEX_PROC(pWakeConditionVariable, "WakeConditionVariable");
    KERNELEX_PROC(pWakeAllConditionVariable, "WakeAllConditionVariable");
    KERNELEX_PROC(pInitializeCriticalSectionEx, "InitializeCriticalSectionEx");
}

static void test_tick_count(void)
{
    ULONGLONG (WINAPI *pNativeGetTickCount64)(void);
    DWORD before = GetTickCount();
    ULONGLONG ticks = pGetTickCount64();
    DWORD after = GetTickCount();

    /* the low 32 bits are what GetTickCount returns */
    CHECK((LONG)((DWORD)ticks - before) >= -50 && (LONG)((DWORD)ticks - after) <= 50);

    if (NATIVE_PROC(pNativeGetTickCount64, "GetTickCount64"))
    {
        ULONGLONG native = pNativeGetTickCount64();
        CHECK(ticks <= native + 50 && native <= ticks + 1000);
    }
}

static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static volatile LONG init_calls;

static BOOL CALLBACK init_once_callback(PINIT_ONCE init_once, PVOID param, PVOID* context)
{
    InterlockedIncrement(&init_calls);
    Sleep(200);    /* make the other threads wait */
    *context = (void*)0x100;
    return TRUE;
}

static DWORD WINAPI init_once_thread(void* arg)
{
    void* context = NULL;

    CHECK(pInitOnceExecuteOnce(&once, init_once_callback, NULL, &context));
    CHECK(context == (void*)0x100);
    return 0;
}

static SRWLOCK lock;
static CONDITION_VARIABLE cv;
static volatile LONG counter, ready;

static DWORD WINAPI srw_thread(void* arg)
{
    int i;

    for (i = 0; i < 100000; i++)
    {
        pAcquireSRWLockExclusive(&lock);
        counter++;
        pReleaseSRWLockExclusive(&lock);
    }
    return 0;
}

static DWORD WINAPI cv_thread(void* arg)
{
    pAcquireSRWLockExclusive(&lock);
    while (!ready)
        CHECK(pSleepConditionVariableSRW(&cv, &lock, 5000, 0));
    pReleaseSRWLockExclusive(&lock);
    return 0;
}

static HANDLE start_thread(LPTHREAD_START_ROUTINE proc, void* arg)
{
    return CreateThread(NULL, 0, proc, arg, 0, NULL);
}

static void wait_threads(HANDLE* threads, DWORD count)
{
    DWORD i;

    CHECK(WaitForMultipleObjects(count, threads, TRUE, 30000) == WAIT_OBJECT_0);
    for (i = 0; i < count; i++) CloseHandle(threads[i]);
}

void test_sync(void)
{
    INIT_ONCE once2 = INIT_ONCE_STATIC_INIT;
    CRITICAL_SECTION cs;
    HANDLE threads[8];
    BOOL pending;
    void* context;
    int i;

    load_procs();
    test_tick_count();

    /* InitOnce: concurrent callers wait for the first one */
    for (i = 0; i < 8; i++) threads[i] = start_thread(init_once_thread, NULL);
    wait_threads(threads, 8);
    CHECK(init_calls == 1);

    CHECK(pInitOnceBeginInitialize(&once2, 0, &pending, &context) && pending);
    CHECK(pInitOnceComplete(&once2, 0, (void*)0x200));
    CHECK(pInitOnceBeginInitialize(&once2, 0, &pending, &context) && !pending && context == (void*)0x200);

    /* SRW locks */
    CHECK(pTryAcquireSRWLockShared(&lock) && pTryAcquireSRWLockShared(&lock));
    CHECK(!pTryAcquireSRWLockExclusive(&lock));
    pReleaseSRWLockShared(&lock);
    pReleaseSRWLockShared(&lock);
    CHECK(pTryAcquireSRWLockExclusive(&lock));
    CHECK(!pTryAcquireSRWLockShared(&lock));
    pReleaseSRWLockExclusive(&lock);

    for (i = 0; i < 4; i++) threads[i] = start_thread(srw_thread, NULL);
    wait_threads(threads, 4);
    CHECK(counter == 400000);

    /* condition variables */
    threads[0] = start_thread(cv_thread, NULL);
    Sleep(100);
    pAcquireSRWLockExclusive(&lock);
    ready = 1;
    pReleaseSRWLockExclusive(&lock);
    pWakeConditionVariable(&cv);
    wait_threads(threads, 1);

    /* unknown flags are rejected without touching the lock */
    pAcquireSRWLockExclusive(&lock);
    CHECK(!pSleepConditionVariableSRW(&cv, &lock, 0, 0x80) && GetLastError() == ERROR_INVALID_PARAMETER);
    pReleaseSRWLockExclusive(&lock);

    CHECK(pInitializeCriticalSectionEx(&cs, 4000, 0));
    CHECK(!pInitializeCriticalSectionEx(&cs, 0x01000000, 0) && GetLastError() == ERROR_INVALID_PARAMETER);
    EnterCriticalSection(&cs);
    CHECK(!pSleepConditionVariableCS(&cv, &cs, 50) && GetLastError() == ERROR_TIMEOUT);
    LeaveCriticalSection(&cs);
    DeleteCriticalSection(&cs);

    test_print("synchronization tests done\n");
}

/* Stress test: writers, readers and condition variable waiters with short
 * timeouts racing each other. A hang means a lost wakeup or a broken lock.
 * Writers and readers yield now and then: on a single processor they would
 * otherwise keep the lock for their whole time slice and starve the waiters. */

static volatile LONG stop, readers, writers, errors;
static volatile LONG operations, wakeups, timeouts;
static LONG value, shadow;    /* only modified under the exclusive lock */

static void count_operation(void)
{
    if (!(InterlockedIncrement(&operations) % 64))
        SwitchToThread();
}

static DWORD WINAPI stress_writer(void* arg)
{
    while (!stop)
    {
        pAcquireSRWLockExclusive(&lock);
        if (InterlockedIncrement(&writers) != 1 || readers) InterlockedIncrement(&errors);
        value++;
        shadow++;
        InterlockedDecrement(&writers);
        pReleaseSRWLockExclusive(&lock);
        if (value % 3) pWakeAllConditionVariable(&cv); else pWakeConditionVariable(&cv);
        count_operation();
    }
    return 0;
}

static DWORD WINAPI stress_reader(void* arg)
{
    while (!stop)
    {
        pAcquireSRWLockShared(&lock);
        InterlockedIncrement(&readers);
        if (writers || value != shadow) InterlockedIncrement(&errors);
        InterlockedDecrement(&readers);
        pReleaseSRWLockShared(&lock);
        count_operation();
    }
    return 0;
}

static DWORD WINAPI stress_waiter(void* arg)
{
    BOOL shared = arg != NULL;

    while (!stop)
    {
        if (shared) pAcquireSRWLockShared(&lock); else pAcquireSRWLockExclusive(&lock);
        if (pSleepConditionVariableSRW(&cv, &lock, 1, shared ? CONDITION_VARIABLE_LOCKMODE_SHARED : 0))
            InterlockedIncrement(&wakeups);
        else if (GetLastError() == ERROR_TIMEOUT)
            InterlockedIncrement(&timeouts);
        else
            InterlockedIncrement(&errors);
        if (!shared && (writers || readers)) InterlockedIncrement(&errors);
        if (shared) pReleaseSRWLockShared(&lock); else pReleaseSRWLockExclusive(&lock);
    }
    return 0;
}

void test_stress(DWORD seconds)
{
    HANDLE threads[24];
    DWORD i, count = 0;
    SYSTEM_INFO info;

    GetSystemInfo(&info);
    test_print("stress test for %lu seconds on %lu processor(s)...\n", seconds, info.dwNumberOfProcessors);
    for (i = 0; i < 4; i++) threads[count++] = start_thread(stress_writer, NULL);
    for (i = 0; i < 8; i++) threads[count++] = start_thread(stress_reader, NULL);
    for (i = 0; i < 12; i++) threads[count++] = start_thread(stress_waiter, (void*)(ULONG_PTR)(i & 1));

    Sleep(seconds * 1000);
    stop = 1;
    wait_threads(threads, count);
    CHECK(!errors);
    test_print("stress test done: %ld operations, %ld wakeups, %ld timeouts, %ld errors\n",
        operations, wakeups, timeouts, errors);
}
