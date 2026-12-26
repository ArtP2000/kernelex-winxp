#include "test.h"

/* XP has no FileNormalizedNameInformation, so GetFinalPathNameByHandle emulates
 * FILE_NAME_NORMALIZED with GetLongPathNameW. To test that code on newer Windows
 * too, file.c is compiled into this file with NtQueryInformationFile rejecting
 * the class the way XP does. */

static NTSTATUS NTAPI NtQueryInformationFile_XP(HANDLE handle, PIO_STATUS_BLOCK io, PVOID buffer, ULONG length,
    FILE_INFORMATION_CLASS info_class)
{
    if (info_class == (FILE_INFORMATION_CLASS)48)    /* FileNormalizedNameInformation */
        return STATUS_INVALID_INFO_CLASS;
    return NtQueryInformationFile(handle, io, buffer, length, info_class);
}

#define NtQueryInformationFile NtQueryInformationFile_XP
#include "../file.c"
#undef NtQueryInformationFile

static void check_path(const WCHAR* path)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);

    CHECK(file != INVALID_HANDLE_VALUE);
    check_final_path(file, path, GetFinalPathNameByHandleW_XP, GetFinalPathNameByHandleA_XP, TRUE);
    CloseHandle(file);
}

void test_normalize(void)
{
    WCHAR dir[MAX_PATH], path[MAX_PATH], short_path[MAX_PATH];
    HANDLE file;

    lstrcpyW(dir, get_test_dir());
    lstrcatW(dir, L"\\Long Directory Name");
    CreateDirectoryW(dir, NULL);
    lstrcpyW(path, dir);
    lstrcatW(path, L"\\Some Long File Name.txt");
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    CloseHandle(file);

    check_path(path);

    /* opened through the 8.3 name, the normalized name must be the long one */
    if (GetShortPathNameW(path, short_path, MAX_PATH) && lstrcmpiW(short_path, path))
        check_path(short_path);
    else
        test_print("8.3 names are disabled on this volume, skipping the short name test\n");

    DeleteFileW(path);
    RemoveDirectoryW(dir);
    RemoveDirectoryW(get_test_dir());
    test_print("FILE_NAME_NORMALIZED emulation tests done\n");
}
