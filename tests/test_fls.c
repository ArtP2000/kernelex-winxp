#include "test.h"

static DWORD (WINAPI *pFlsAlloc)(PFLS_CALLBACK_FUNCTION);
static BOOL (WINAPI *pFlsFree)(DWORD);
static PVOID (WINAPI *pFlsGetValue)(DWORD);
static BOOL (WINAPI *pFlsSetValue)(DWORD, PVOID);

static volatile LONG callback_count;
static PVOID volatile callback_value;
static DWORD fls_index;

static void WINAPI fls_callback(PVOID value)
{
    InterlockedIncrement(&callback_count);
    callback_value = value;
}

static DWORD WINAPI fls_thread(void* arg)
{
    CHECK(pFlsGetValue(fls_index) == NULL);
    CHECK(pFlsSetValue(fls_index, (void*)0x5678));
    CHECK(pFlsGetValue(fls_index) == (void*)0x5678);
    return 0;
}

void test_fls(void)
{
    DWORD indexes[200], count, i;
    HANDLE thread;

    KERNELEX_PROC(pFlsAlloc, "FlsAlloc");
    KERNELEX_PROC(pFlsFree, "FlsFree");
    KERNELEX_PROC(pFlsGetValue, "FlsGetValue");
    KERNELEX_PROC(pFlsSetValue, "FlsSetValue");

    fls_index = pFlsAlloc(fls_callback);
    CHECK(fls_index != FLS_OUT_OF_INDEXES && fls_index != 0);
    SetLastError(0xdeadbeef);
    CHECK(pFlsGetValue(fls_index) == NULL && GetLastError() == ERROR_SUCCESS);
    SetLastError(42);
    CHECK(pFlsSetValue(fls_index, (void*)0x1234));
    CHECK(GetLastError() == 42);    /* the last error is preserved on success */
    CHECK(pFlsGetValue(fls_index) == (void*)0x1234);

    /* the callback runs when a thread exits */
    callback_count = 0;
    callback_value = NULL;
    thread = CreateThread(NULL, 0, fls_thread, NULL, 0, NULL);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    CHECK(callback_count == 1 && callback_value == (void*)0x5678);

    /* and for the values of all threads when the index is freed */
    callback_count = 0;
    callback_value = NULL;
    CHECK(pFlsFree(fls_index));
    CHECK(callback_count == 1 && callback_value == (void*)0x1234);
    CHECK(!pFlsFree(fls_index) && GetLastError() == ERROR_INVALID_PARAMETER);

    CHECK(pFlsGetValue(0) == NULL && GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(!pFlsSetValue(128, NULL) && GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(!pFlsFree(0) && GetLastError() == ERROR_INVALID_PARAMETER);

    /* 127 usable slots, slot 0 is reserved (our XP implementation has its own index space;
     * the native one is process-global and may already have slots in use) */
    for (count = 0; count < ARRAYSIZE(indexes); count++)
        if ((indexes[count] = pFlsAlloc(NULL)) == FLS_OUT_OF_INDEXES) break;
    if (g_force_xp)
        CHECK(count == 127 && GetLastError() == ERROR_NOT_ENOUGH_MEMORY);
    for (i = 0; i < count; i++)
        CHECK(pFlsFree(indexes[i]));

    /* a reused slot starts out empty */
    fls_index = pFlsAlloc(fls_callback);
    CHECK(pFlsGetValue(fls_index) == NULL);
    CHECK(pFlsFree(fls_index));

    test_print("FLS tests done\n");
}
