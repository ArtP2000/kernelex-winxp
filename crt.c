#include "priv.h"

/* The library is built without a C runtime. These are the CRT functions it uses,
 * including the memset/memcpy calls the compiler generates on its own. They are
 * written with string instructions, so the optimizer cannot turn them back into
 * calls to themselves. */

#pragma function(memcpy, memmove, memset, strlen, wcslen)

void* __cdecl memcpy(void* dst, const void* src, size_t n)
{
    __movsb(dst, src, n);
    return dst;
}

void* __cdecl memmove(void* dst, const void* src, size_t n)
{
    volatile unsigned char* d = dst;
    const unsigned char* s = src;

    if (d <= s || d >= s + n)
        __movsb(dst, src, n);
    else
        while (n--) d[n] = s[n];
    return dst;
}

void* __cdecl memset(void* dst, int c, size_t n)
{
    __stosb(dst, (unsigned char)c, n);
    return dst;
}

size_t __cdecl strlen(const char* str)
{
    const char* p = str;

    while (*p) p++;
    return p - str;
}

size_t __cdecl wcslen(const wchar_t* str)
{
    const wchar_t* p = str;

    while (*p) p++;
    return p - str;
}
