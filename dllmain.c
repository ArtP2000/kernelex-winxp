#include "priv.h"

/* Entry point of the DLL; there is no CRT startup code in front of it.
 * Don't call DisableThreadLibraryCalls: DLL_THREAD_DETACH is needed to run
 * the FLS callbacks of exiting threads. */
BOOL WINAPI DllMain(HINSTANCE hInstDLL, DWORD fdwReason, LPVOID lpReserved)
{
    switch (fdwReason)
    {
    case DLL_PROCESS_ATTACH:
        InitializeCompat(hInstDLL);
        if (!InitializeRunOnce())
            return FALSE;
        if (!InitializeFls())
        {
            CleanupRunOnce();
            return FALSE;
        }
        break;

    case DLL_THREAD_DETACH:
        CleanupFlsThread();
        break;

    case DLL_PROCESS_DETACH:
        /* On process termination the system reclaims everything */
        if (lpReserved == NULL)
        {
            CleanupFls();
            CleanupRunOnce();
            CleanupAlertEvents();
        }
        break;
    }
    return TRUE;
}
