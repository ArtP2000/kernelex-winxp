#include "priv.h"
#include <strsafe.h>

NTSYSAPI WCHAR WINAPI RtlUpcaseUnicodeChar(WCHAR);

int WINAPI CompareStringOrdinal_XP(
    _In_NLS_string_(cchCount1) LPCWCH lpString1,
    _In_ int cchCount1,
    _In_NLS_string_(cchCount2) LPCWCH lpString2,
    _In_ int cchCount2,
    _In_ BOOL bIgnoreCase
)
{
    if ((bIgnoreCase == TRUE || bIgnoreCase == FALSE)
        && lpString1 && lpString2)
    {
        if (cchCount1 >= 0 || cchCount2 >= 0)
        {
            //CompareStringOrdinalCounted

            size_t __cchCount1;
            if (cchCount1 >= 0)
            {
                __cchCount1 = cchCount1;
            }
            else if (cchCount1 == -1)
            {
                if (FAILED(StringCchLengthW(lpString1, cchCount2 + 1, &__cchCount1)))
                {
                    __cchCount1 = cchCount2 + 1;
                }
            }
            else
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return 0;
            }

            size_t __cchCount2;
            if (cchCount2 >= 0)
            {
                __cchCount2 = cchCount2;
            }
            else if (cchCount2 == -1)
            {
                if (FAILED(StringCchLengthW(lpString2, cchCount1 + 1, &__cchCount2)))
                {
                    __cchCount2 = cchCount1 + 1;
                }
            }
            else
            {
                SetLastError(ERROR_INVALID_PARAMETER);
                return 0;
            }

            size_t cchLength = min(__cchCount1, __cchCount2);

            if (bIgnoreCase)
            {
                for (size_t Index = 0; Index != cchLength; ++Index)
                {
                    auto ch1 = lpString1[Index];
                    auto ch2 = lpString2[Index];

                    if (ch1 != ch2)
                    {
                        ch1 = RtlUpcaseUnicodeChar(ch1);
                        ch2 = RtlUpcaseUnicodeChar(ch2);

                        if (ch1 > ch2)
                        {
                            return CSTR_GREATER_THAN;
                        }
                        else if (ch1 < ch2)
                        {
                            return CSTR_LESS_THAN;
                        }
                    }
                }
            }
            else
            {
                for (size_t Index = 0; Index != cchLength; ++Index)
                {
                    auto ch1 = lpString1[Index];
                    auto ch2 = lpString2[Index];

                    if (ch1 > ch2)
                    {
                        return CSTR_GREATER_THAN;
                    }
                    else if (ch1 < ch2)
                    {
                        return CSTR_LESS_THAN;
                    }
                }
            }

            if (__cchCount1 == __cchCount2)
                return CSTR_EQUAL;
            else if (__cchCount1 > __cchCount2)
                return CSTR_GREATER_THAN;
            else
                return CSTR_LESS_THAN;
        }

        if (cchCount1 == -1 && cchCount2 == -1)
        {
            //CompareStringOrdinalNullTerminated
            if (bIgnoreCase)
            {
                for (;; ++lpString1, ++lpString2)
                {
                    auto ch1 = *lpString1;
                    auto ch2 = *lpString2;

                    if (ch1 != ch2)
                    {
                        ch1 = RtlUpcaseUnicodeChar(ch1);
                        ch2 = RtlUpcaseUnicodeChar(ch2);

                        if (ch1 > ch2)
                        {
                            return CSTR_GREATER_THAN;
                        }
                        else if (ch1 < ch2)
                        {
                            return CSTR_LESS_THAN;
                        }
                    }

                    if (ch1 == '\0')
                    {
                        return CSTR_EQUAL;
                    }
                }
            }
            else
            {
                for (;; ++lpString1, ++lpString2)
                {
                    auto ch1 = *lpString1;
                    auto ch2 = *lpString2;
                    if (ch1 > ch2)
                    {
                        return CSTR_GREATER_THAN;
                    }
                    else if (ch1 < ch2)
                    {
                        return CSTR_LESS_THAN;
                    }
                    else
                    {
                        if (ch1 == '\0')
                        {
                            return CSTR_EQUAL;
                        }
                    }
                }
            }
        }
    }

    SetLastError(ERROR_INVALID_PARAMETER);
    return 0;
}

/******************************************************************************
 *	CompareStringEx   (kernelbase.@)
 */
INT WINAPI CompareStringEx_XP(const WCHAR* locale, DWORD flags, const WCHAR* str1, int len1,
    const WCHAR* str2, int len2, NLSVERSIONINFO* version,
    void* reserved, LPARAM handle)
{
    UNREFERENCED_PARAMETER(version);
    UNREFERENCED_PARAMETER(reserved);
    UNREFERENCED_PARAMETER(handle);

    flags &= (NORM_IGNORECASE |
        NORM_IGNOREKANATYPE |
        NORM_IGNORENONSPACE |
        NORM_IGNORESYMBOLS |
        NORM_IGNOREWIDTH |
        SORT_STRINGSORT);

    return CompareStringW(LOCALE_USER_DEFAULT, flags, str1, len1, str2, len2);
}