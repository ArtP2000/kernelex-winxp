#include "test.h"

static BOOL (WINAPI *pGetFileInformationByHandleEx)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
static BOOL (WINAPI *pSetFileInformationByHandle)(HANDLE, FILE_INFO_BY_HANDLE_CLASS, LPVOID, DWORD);
static GET_FINAL_PATH_W pGetFinalPathNameByHandleW;
static GET_FINAL_PATH_A pGetFinalPathNameByHandleA;
static BOOLEAN (WINAPI *pCreateSymbolicLinkW)(LPCWSTR, LPCWSTR, DWORD);
static BOOLEAN (WINAPI *pCreateSymbolicLinkA)(LPCSTR, LPCSTR, DWORD);

const WCHAR* get_test_dir(void)
{
    static WCHAR dir[MAX_PATH];

    if (!dir[0])
    {
        GetTempPathW(MAX_PATH, dir);
        lstrcatW(dir, L"kxtest");
    }
    CreateDirectoryW(dir, NULL);
    return dir;
}

/* Builds what GetFinalPathNameByHandle should return for a file opened with the
 * given full DOS path, using only APIs that exist on XP. */
static BOOL get_expected_final_path(const WCHAR* path, DWORD flags, WCHAR* expected)
{
    WCHAR drive[] = { path[0], ':', 0 };
    WCHAR root[] = { path[0], ':', '\\', 0 };
    WCHAR name[MAX_PATH];

    if (flags & FILE_NAME_OPENED)
        lstrcpyW(name, path);
    else if (!GetLongPathNameW(path, name, MAX_PATH))
        return FALSE;

    switch (flags & (VOLUME_NAME_GUID | VOLUME_NAME_NT | VOLUME_NAME_NONE))
    {
    case VOLUME_NAME_DOS:
        lstrcpyW(expected, L"\\\\?\\");
        lstrcatW(expected, drive);
        break;
    case VOLUME_NAME_GUID:    /* \\?\Volume{...}\ without the trailing backslash */
        if (!GetVolumeNameForVolumeMountPointW(root, expected, MAX_PATH)) return FALSE;
        expected[lstrlenW(expected) - 1] = 0;
        break;
    case VOLUME_NAME_NT:      /* \Device\HarddiskVolume1 */
        if (!QueryDosDeviceW(drive, expected, MAX_PATH)) return FALSE;
        break;
    default:
        expected[0] = 0;
        break;
    }
    lstrcatW(expected, name + 2);
    return TRUE;
}

void check_final_path(HANDLE handle, const WCHAR* path, GET_FINAL_PATH_W pGetW, GET_FINAL_PATH_A pGetA, BOOL strict)
{
    static const DWORD volume_flags[] = { VOLUME_NAME_DOS, VOLUME_NAME_GUID, VOLUME_NAME_NT, VOLUME_NAME_NONE };
    static const DWORD name_flags[] = { FILE_NAME_NORMALIZED, FILE_NAME_OPENED };
    /* static: large stack frames would need __chkstk from the CRT */
    static WCHAR expected[MAX_PATH * 2], result[MAX_PATH * 2], native[MAX_PATH * 2];
    static char expected_a[MAX_PATH * 2], result_a[MAX_PATH * 2];
    GET_FINAL_PATH_W pNativeGetW;
    int v, n;

    NATIVE_PROC(pNativeGetW, "GetFinalPathNameByHandleW");

    for (v = 0; v < ARRAYSIZE(volume_flags); v++)
    for (n = 0; n < ARRAYSIZE(name_flags); n++)
    {
        DWORD flags = volume_flags[v] | name_flags[n];
        DWORD len = pGetW(handle, result, ARRAYSIZE(result), flags);
        DWORD len_a;

        CHECK(get_expected_final_path(path, flags, expected));
        CHECK(len == (DWORD)lstrlenW(expected) && !lstrcmpiW(result, expected));
        if (len != (DWORD)lstrlenW(expected) || lstrcmpiW(result, expected))
            test_print("  flags %lx: got %lu '%ls', expected '%ls'\n", flags, len, len ? result : L"", expected);

        if (pNativeGetW)
        {
            DWORD native_len = pNativeGetW(handle, native, ARRAYSIZE(native), flags);
            CHECK(native_len == len && !lstrcmpiW(native, result));
        }

        /* too small buffer: the required size, including the terminating null (our XP behavior) */
        if (strict)
            CHECK(pGetW(handle, result, 3, flags) == len + 1);

        WideCharToMultiByte(AreFileApisANSI() ? CP_ACP : CP_OEMCP, 0, expected, -1, expected_a, sizeof(expected_a), NULL, NULL);
        len_a = pGetA(handle, result_a, sizeof(result_a), flags);
        CHECK(len_a == (DWORD)lstrlenA(expected_a) && !lstrcmpiA(result_a, expected_a));
        if (strict)
            CHECK(pGetA(handle, result_a, 3, flags) == len_a + 1);
    }
}

static void test_file_info(const WCHAR* path)
{
    BYTE buffer[2048];
    FILE_STANDARD_INFO* standard = (FILE_STANDARD_INFO*)buffer;
    FILE_NAME_INFO* name = (FILE_NAME_INFO*)buffer;
    FILE_RENAME_INFO* rename = (FILE_RENAME_INFO*)buffer;
    FILE_END_OF_FILE_INFO eof;
    FILE_DISPOSITION_INFO disposition;
    WCHAR new_path[MAX_PATH];
    HANDLE file;
    DWORD written;

    file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
        CREATE_ALWAYS, 0, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    WriteFile(file, "hello world", 11, &written, NULL);

    CHECK(pGetFileInformationByHandleEx(file, FileBasicInfo, buffer, sizeof(FILE_BASIC_INFO)));
    CHECK(pGetFileInformationByHandleEx(file, FileStandardInfo, buffer, sizeof(buffer)) && standard->EndOfFile.QuadPart == 11);
    CHECK(!pGetFileInformationByHandleEx(file, FileStandardInfo, buffer, 4) && GetLastError() == ERROR_BAD_LENGTH);
    CHECK(!pGetFileInformationByHandleEx(file, (FILE_INFO_BY_HANDLE_CLASS)100, buffer, sizeof(buffer)) &&
        GetLastError() == ERROR_INVALID_PARAMETER);
    /* FileStorageInfo isn't backed by XP; newer Windows does support it */
    if (g_force_xp)
        CHECK(!pGetFileInformationByHandleEx(file, FileStorageInfo, buffer, sizeof(buffer)) &&
            GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(pGetFileInformationByHandleEx(file, FileStreamInfo, buffer, sizeof(buffer)));
    CHECK(pGetFileInformationByHandleEx(file, FileAttributeTagInfo, buffer, sizeof(buffer)));

    /* the name relative to the volume, as opened */
    CHECK(pGetFileInformationByHandleEx(file, FileNameInfo, buffer, sizeof(buffer) - sizeof(WCHAR)));
    name->FileName[name->FileNameLength / sizeof(WCHAR)] = 0;
    CHECK(!lstrcmpiW(name->FileName, path + 2));

    check_final_path(file, path, pGetFinalPathNameByHandleW, pGetFinalPathNameByHandleA, g_force_xp);

    eof.EndOfFile.QuadPart = 5;
    CHECK(pSetFileInformationByHandle(file, FileEndOfFileInfo, &eof, sizeof(eof)));
    CHECK(pGetFileInformationByHandleEx(file, FileStandardInfo, buffer, sizeof(buffer)) && standard->EndOfFile.QuadPart == 5);

    lstrcpyW(new_path, get_test_dir());
    lstrcatW(new_path, L"\\renamed.txt");
    DeleteFileW(new_path);
    memset(buffer, 0, sizeof(buffer));
    rename->FileNameLength = lstrlenW(new_path) * sizeof(WCHAR);
    lstrcpyW(rename->FileName, new_path);
    CHECK(pSetFileInformationByHandle(file, FileRenameInfo, rename, sizeof(buffer)));
    CHECK(GetFileAttributesW(new_path) != INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES);
    check_final_path(file, new_path, pGetFinalPathNameByHandleW, pGetFinalPathNameByHandleA, g_force_xp);

    disposition.DeleteFile = TRUE;
    CHECK(pSetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition)));
    CloseHandle(file);
    CHECK(GetFileAttributesW(new_path) == INVALID_FILE_ATTRIBUTES);
}

static void test_directory_info(void)
{
    BYTE buffer[2048];
    HANDLE dir;

    dir = CreateFileW(get_test_dir(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, NULL);
    CHECK(dir != INVALID_HANDLE_VALUE);
    CHECK(pGetFileInformationByHandleEx(dir, FileIdBothDirectoryRestartInfo, buffer, sizeof(buffer)) &&
        ((FILE_ID_BOTH_DIR_INFO*)buffer)->FileNameLength);
    CHECK(pGetFileInformationByHandleEx(dir, FileFullDirectoryRestartInfo, buffer, sizeof(buffer)) &&
        ((FILE_FULL_DIR_INFO*)buffer)->FileNameLength);
    check_final_path(dir, get_test_dir(), pGetFinalPathNameByHandleW, pGetFinalPathNameByHandleA, g_force_xp);
    CloseHandle(dir);
}

/* Opens <link>\inside.txt through the directory link and checks it reads back "hi",
 * proving the link is followed. */
static void check_traversal(const WCHAR* link)
{
    WCHAR through[MAX_PATH];
    char data[8] = { 0 };
    HANDLE file;
    DWORD read;

    lstrcpyW(through, link);
    lstrcatW(through, L"\\inside.txt");
    file = CreateFileW(through, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    if (file == INVALID_HANDLE_VALUE) return;
    CHECK(ReadFile(file, data, 2, &read, NULL) && read == 2 && data[0] == 'h' && data[1] == 'i');
    CloseHandle(file);
}

static void check_reparse_tag(const WCHAR* link, DWORD expected_tag)
{
    BYTE buffer[1024];
    HANDLE handle;
    DWORD size;

    handle = CreateFileW(link, 0, FILE_SHARE_READ, NULL, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    CHECK(handle != INVALID_HANDLE_VALUE);
    if (handle == INVALID_HANDLE_VALUE) return;
    CHECK(DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, NULL, 0, buffer, sizeof(buffer), &size, NULL) &&
        *(DWORD*)buffer == expected_tag);
    CloseHandle(handle);
}

/* On XP a directory symbolic link is emulated with a junction (which XP can follow),
 * a file symbolic link is refused, and relative targets are resolved against the link. */
static void test_symlink(void)
{
    WCHAR target[MAX_PATH], inside[MAX_PATH], link[MAX_PATH], file_link[MAX_PATH];
    HANDLE file;
    DWORD written;

    /* a target directory with a file in it */
    lstrcpyW(target, get_test_dir());
    lstrcatW(target, L"\\junc_target");
    CreateDirectoryW(target, NULL);
    lstrcpyW(inside, target);
    lstrcatW(inside, L"\\inside.txt");
    file = CreateFileW(inside, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(file, "hi", 2, &written, NULL);
    CloseHandle(file);

    lstrcpyW(link, get_test_dir());
    lstrcatW(link, L"\\junc_link");
    lstrcpyW(file_link, get_test_dir());
    lstrcatW(file_link, L"\\file_link.txt");
    RemoveDirectoryW(link);
    DeleteFileW(file_link);

    /* invalid flags are always rejected */
    CHECK(!pCreateSymbolicLinkW(link, target, 0x80) && GetLastError() == ERROR_INVALID_PARAMETER);

    if (g_force_xp)
    {
        /* directory link via absolute target -> junction that can be followed */
        CHECK(pCreateSymbolicLinkW(link, target, SYMBOLIC_LINK_FLAG_DIRECTORY));
        check_reparse_tag(link, IO_REPARSE_TAG_MOUNT_POINT);
        check_traversal(link);
        CHECK(RemoveDirectoryW(link));    /* removes the link, not the target */
        CHECK(GetFileAttributesW(inside) != INVALID_FILE_ATTRIBUTES);

        /* a relative target is resolved against the link's own directory */
        CHECK(pCreateSymbolicLinkW(link, L"junc_target", SYMBOLIC_LINK_FLAG_DIRECTORY));
        check_traversal(link);
        CHECK(RemoveDirectoryW(link));

        /* a rooted target ("\dir") is on the volume of the link */
        if (target[1] == ':')
        {
            CHECK(pCreateSymbolicLinkW(link, target + 2, SYMBOLIC_LINK_FLAG_DIRECTORY));
            check_traversal(link);
            CHECK(RemoveDirectoryW(link));
        }

        /* file links cannot be followed on XP and must be refused, not faked */
        CHECK(!pCreateSymbolicLinkW(file_link, L"inside.txt", 0) && GetLastError() == ERROR_NOT_SUPPORTED);
        CHECK(GetFileAttributesW(file_link) == INVALID_FILE_ATTRIBUTES);

        /* the ANSI entry point takes the same junction route */
        {
            char link_a[MAX_PATH], target_a[MAX_PATH];

            WideCharToMultiByte(CP_ACP, 0, link, -1, link_a, sizeof(link_a), NULL, NULL);
            WideCharToMultiByte(CP_ACP, 0, target, -1, target_a, sizeof(target_a), NULL, NULL);
            CHECK(pCreateSymbolicLinkA(link_a, target_a, SYMBOLIC_LINK_FLAG_DIRECTORY));
            check_traversal(link);
            CHECK(RemoveDirectoryW(link));
        }
        test_print("directory junctions created and followed\n");
    }
    else if (pCreateSymbolicLinkW(link, target, SYMBOLIC_LINK_FLAG_DIRECTORY))
    {
        /* native path: a real directory symbolic link */
        check_reparse_tag(link, IO_REPARSE_TAG_SYMLINK);
        check_traversal(link);
        CHECK(RemoveDirectoryW(link));
        test_print("native symbolic links created and followed\n");
    }
    else
    {
        DWORD error = GetLastError();
        test_print("native CreateSymbolicLinkW failed with %lu (needs privilege)\n", error);
        CHECK(error == ERROR_PRIVILEGE_NOT_HELD || error == ERROR_ACCESS_DENIED);
    }

    DeleteFileW(inside);
    RemoveDirectoryW(target);
}

void test_file(void)
{
    WCHAR path[MAX_PATH];

    KERNELEX_PROC(pGetFileInformationByHandleEx, "GetFileInformationByHandleEx");
    KERNELEX_PROC(pSetFileInformationByHandle, "SetFileInformationByHandle");
    KERNELEX_PROC(pGetFinalPathNameByHandleW, "GetFinalPathNameByHandleW");
    KERNELEX_PROC(pGetFinalPathNameByHandleA, "GetFinalPathNameByHandleA");
    KERNELEX_PROC(pCreateSymbolicLinkW, "CreateSymbolicLinkW");
    KERNELEX_PROC(pCreateSymbolicLinkA, "CreateSymbolicLinkA");

    lstrcpyW(path, get_test_dir());
    lstrcatW(path, L"\\Long File Name.txt");
    test_file_info(path);
    test_directory_info();
    test_symlink();
    RemoveDirectoryW(get_test_dir());

    test_print("file tests done\n");
}
