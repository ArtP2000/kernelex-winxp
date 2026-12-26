#include "priv.h"

LONG64 WINAPI InterlockedCompareExchange64_XP(
    LONG64 volatile* Destination,
    LONG64 Exchange,
    LONG64 Comparand)
{
    /* Just call the intrinsic */
    return _InterlockedCompareExchange64(Destination, Exchange, Comparand);
}