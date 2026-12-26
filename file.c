#include "priv.h"

/*
 * File functions added in Vista / Windows 7 / Windows 8.
 *
 * Based on xpext (https://github.com/zeroclear/xpext, xpext_ver4/k32_file.cpp),
 * which reimplements the Windows 7 / 8.1 code on top of XP.
 */

/* FILE_INFORMATION_CLASS values (winternl.h only defines FileDirectoryInformation) */
#define FileFullDirectoryInformation    ((FILE_INFORMATION_CLASS)2)
#define FileBasicInformation            ((FILE_INFORMATION_CLASS)4)
#define FileStandardInformation         ((FILE_INFORMATION_CLASS)5)
#define FileNameInformation             ((FILE_INFORMATION_CLASS)9)
#define FileRenameInformation           ((FILE_INFORMATION_CLASS)10)
#define FileDispositionInformation      ((FILE_INFORMATION_CLASS)13)
#define FileAlignmentInformation        ((FILE_INFORMATION_CLASS)17)
#define FileAllocationInformation       ((FILE_INFORMATION_CLASS)19)
#define FileEndOfFileInformation        ((FILE_INFORMATION_CLASS)20)
#define FileStreamInformation           ((FILE_INFORMATION_CLASS)22)
#define FileCompressionInformation      ((FILE_INFORMATION_CLASS)28)
#define FileAttributeTagInformation     ((FILE_INFORMATION_CLASS)35)
#define FileIdBothDirectoryInformation  ((FILE_INFORMATION_CLASS)37)
#define FileIoPriorityHintInformation   ((FILE_INFORMATION_CLASS)43)    /* Vista+ */
#define FileNormalizedNameInformation   ((FILE_INFORMATION_CLASS)48)    /* Vista+ */
#define FileRemoteProtocolInformation   ((FILE_INFORMATION_CLASS)55)    /* Windows 7+ */
#define FileIdInformation               ((FILE_INFORMATION_CLASS)59)    /* Windows 8+ */
#define FileIdExtdDirectoryInformation  ((FILE_INFORMATION_CLASS)60)    /* Windows 8+ */

#define ObjectNameInformation           ((OBJECT_INFORMATION_CLASS)1)

typedef struct _OBJECT_NAME_INFORMATION
{
    UNICODE_STRING Name;
} OBJECT_NAME_INFORMATION;

typedef struct _FILE_NAME_INFORMATION
{
    ULONG FileNameLength;
    WCHAR FileName[1];
} FILE_NAME_INFORMATION;

typedef struct _FILE_DISPOSITION_INFORMATION
{
    BOOLEAN DeleteFile;
} FILE_DISPOSITION_INFORMATION;

typedef struct _REPARSE_DATA_BUFFER
{
    ULONG ReparseTag;
    USHORT ReparseDataLength;
    USHORT Reserved;
    union
    {
        struct
        {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            ULONG Flags;
            WCHAR PathBuffer[1];
        } SymbolicLinkReparseBuffer;
        struct
        {
            USHORT SubstituteNameOffset;
            USHORT SubstituteNameLength;
            USHORT PrintNameOffset;
            USHORT PrintNameLength;
            WCHAR PathBuffer[1];
        } MountPointReparseBuffer;
        struct
        {
            UCHAR DataBuffer[1];
        } GenericReparseBuffer;
    } DUMMYUNIONNAME;
} REPARSE_DATA_BUFFER;

#define SYMLINK_FLAG_RELATIVE   1

/* mountmgr.h */
#define MOUNTMGR_DOS_DEVICE_NAME                L"\\\\.\\MountPointManager"
#define MOUNTMGRCONTROLTYPE                     0x0000006D /* 'm' */
#define IOCTL_MOUNTMGR_QUERY_POINTS             CTL_CODE(MOUNTMGRCONTROLTYPE, 2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH    CTL_CODE(MOUNTMGRCONTROLTYPE, 12, METHOD_BUFFERED, FILE_ANY_ACCESS)

/* IOCTL_MOUNTMGR_QUERY_POINTS input */
typedef struct _MOUNTMGR_MOUNT_POINT
{
    ULONG SymbolicLinkNameOffset;
    USHORT SymbolicLinkNameLength;
    ULONG UniqueIdOffset;
    USHORT UniqueIdLength;
    ULONG DeviceNameOffset;
    USHORT DeviceNameLength;
} MOUNTMGR_MOUNT_POINT;

/* IOCTL_MOUNTMGR_QUERY_POINTS output */
typedef struct _MOUNTMGR_MOUNT_POINTS
{
    ULONG Size;
    ULONG NumberOfMountPoints;
    MOUNTMGR_MOUNT_POINT MountPoints[1];
} MOUNTMGR_MOUNT_POINTS;

/* IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH input */
typedef struct _MOUNTMGR_TARGET_NAME
{
    USHORT DeviceNameLength;
    WCHAR DeviceName[1];
} MOUNTMGR_TARGET_NAME;

/* IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH output */
typedef struct _MOUNTMGR_VOLUME_PATHS
{
    ULONG MultiSzLength;
    WCHAR MultiSz[1];
} MOUNTMGR_VOLUME_PATHS;

#define MOUNTMGR_IS_VOLUME_NAME(s) (                                          \
    ((s)->Length == 96 || ((s)->Length == 98 && (s)->Buffer[48] == '\\')) && \
    (s)->Buffer[0] == '\\' &&                                                \
    ((s)->Buffer[1] == '?' || (s)->Buffer[1] == '\\') &&                     \
    (s)->Buffer[2] == '?' &&                                                 \
    (s)->Buffer[3] == '\\' &&                                                \
    (s)->Buffer[4] == 'V' &&                                                 \
    (s)->Buffer[5] == 'o' &&                                                 \
    (s)->Buffer[6] == 'l' &&                                                 \
    (s)->Buffer[7] == 'u' &&                                                 \
    (s)->Buffer[8] == 'm' &&                                                 \
    (s)->Buffer[9] == 'e' &&                                                 \
    (s)->Buffer[10] == '{' &&                                                \
    (s)->Buffer[19] == '-' &&                                                \
    (s)->Buffer[24] == '-' &&                                                \
    (s)->Buffer[29] == '-' &&                                                \
    (s)->Buffer[34] == '-' &&                                                \
    (s)->Buffer[47] == '}'                                                   \
    )

static BOOL set_ntstatus_file(NTSTATUS status)
{
    if (NT_SUCCESS(status)) return TRUE;
    BaseSetLastNTError(status);
    return FALSE;
}

/* Concatenates two strings into a new heap buffer with extra characters of free space */
static WCHAR* concat_strings(const WCHAR* str1, const WCHAR* str2, size_t extra)
{
    size_t len1 = wcslen(str1), len2 = wcslen(str2);
    WCHAR* ret = heap_alloc((len1 + len2 + extra + 1) * sizeof(WCHAR));

    if (!ret)
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    memcpy(ret, str1, len1 * sizeof(WCHAR));
    memcpy(ret + len1, str2, (len2 + 1) * sizeof(WCHAR));
    return ret;
}

enum { QUERY_FILE = 1, QUERY_DIRECTORY, QUERY_DIRECTORY_RESTART, QUERY_VOLUME };

static const struct
{
    BYTE Query;
    FILE_INFORMATION_CLASS Class;
    DWORD Size;
} get_info_classes[] =
{
    [FileBasicInfo]                  = { QUERY_FILE, FileBasicInformation, sizeof(FILE_BASIC_INFO) },
    [FileStandardInfo]               = { QUERY_FILE, FileStandardInformation, sizeof(FILE_STANDARD_INFO) },
    [FileNameInfo]                   = { QUERY_FILE, FileNameInformation, sizeof(FILE_NAME_INFO) },
    [FileStreamInfo]                 = { QUERY_FILE, FileStreamInformation, sizeof(FILE_STREAM_INFO) },
    [FileCompressionInfo]            = { QUERY_FILE, FileCompressionInformation, sizeof(FILE_COMPRESSION_INFO) },
    [FileAttributeTagInfo]           = { QUERY_FILE, FileAttributeTagInformation, sizeof(FILE_ATTRIBUTE_TAG_INFO) },
    [FileIdBothDirectoryInfo]        = { QUERY_DIRECTORY, FileIdBothDirectoryInformation, sizeof(FILE_ID_BOTH_DIR_INFO) },
    [FileIdBothDirectoryRestartInfo] = { QUERY_DIRECTORY_RESTART, FileIdBothDirectoryInformation, sizeof(FILE_ID_BOTH_DIR_INFO) },
    [FileRemoteProtocolInfo]         = { QUERY_FILE, FileRemoteProtocolInformation, sizeof(FILE_REMOTE_PROTOCOL_INFO) },
    [FileFullDirectoryInfo]          = { QUERY_DIRECTORY, FileFullDirectoryInformation, sizeof(FILE_FULL_DIR_INFO) },
    [FileFullDirectoryRestartInfo]   = { QUERY_DIRECTORY_RESTART, FileFullDirectoryInformation, sizeof(FILE_FULL_DIR_INFO) },
    [FileStorageInfo]                = { QUERY_VOLUME, 0, sizeof(FILE_STORAGE_INFO) },
    [FileAlignmentInfo]              = { QUERY_FILE, FileAlignmentInformation, sizeof(FILE_ALIGNMENT_INFO) },
    [FileIdInfo]                     = { QUERY_FILE, FileIdInformation, sizeof(FILE_ID_INFO) },
    [FileIdExtdDirectoryInfo]        = { QUERY_DIRECTORY, FileIdExtdDirectoryInformation, sizeof(FILE_ID_EXTD_DIR_INFO) },
    [FileIdExtdDirectoryRestartInfo] = { QUERY_DIRECTORY_RESTART, FileIdExtdDirectoryInformation, sizeof(FILE_ID_EXTD_DIR_INFO) },
};

/***********************************************************************
 *           GetFileInformationByHandleEx   (kernelbase.@)
 *
 * Based on Windows 8.1 (6.3.9600.17415); the classes from FileFullDirectoryInfo
 * on were added in Windows 8.
 *
 * XP doesn't support FILE_INFORMATION_CLASS values above 41, so for
 * FileRemoteProtocolInfo, FileIdInfo and FileIdExtdDirectory(Restart)Info
 * the kernel returns STATUS_INVALID_INFO_CLASS, which is reported as
 * ERROR_INVALID_PARAMETER.
 */
BOOL WINAPI GetFileInformationByHandleEx_XP(HANDLE hFile, FILE_INFO_BY_HANDLE_CLASS InformationByHandleClass,
    LPVOID lpFileInformation, DWORD dwBufferSize)
{
    IO_STATUS_BLOCK IoStatusBlock;
    NTSTATUS Status;

    if (g_native.GetFileInformationByHandleEx)
        return g_native.GetFileInformationByHandleEx(hFile, InformationByHandleClass, lpFileInformation, dwBufferSize);

    if ((ULONG)InformationByHandleClass >= ARRAYSIZE(get_info_classes) ||
        !get_info_classes[InformationByHandleClass].Query)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (dwBufferSize < get_info_classes[InformationByHandleClass].Size)
    {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }

    switch (get_info_classes[InformationByHandleClass].Query)
    {
    case QUERY_VOLUME:
        /* Windows queries FileFsSectorSizeInformation (11) with NtQueryVolumeInformationFile.
         * XP doesn't support FS_INFORMATION_CLASS values above 10 and would return
         * STATUS_INVALID_INFO_CLASS, so don't make the call at all. */
        Status = STATUS_INVALID_INFO_CLASS;
        break;

    case QUERY_DIRECTORY:
    case QUERY_DIRECTORY_RESTART:
        Status = NtQueryDirectoryFile(hFile, NULL, NULL, NULL, &IoStatusBlock, lpFileInformation, dwBufferSize,
            get_info_classes[InformationByHandleClass].Class, FALSE, NULL,
            get_info_classes[InformationByHandleClass].Query == QUERY_DIRECTORY_RESTART);
        if (Status == STATUS_PENDING)
        {
            Status = NtWaitForSingleObject(hFile, FALSE, NULL);
            if (NT_SUCCESS(Status))
                Status = IoStatusBlock.Status;
        }
        break;

    default:
        Status = NtQueryInformationFile(hFile, &IoStatusBlock, lpFileInformation, dwBufferSize,
            get_info_classes[InformationByHandleClass].Class);
        break;
    }

    if (NT_SUCCESS(Status) && InformationByHandleClass == FileStreamInfo && !IoStatusBlock.Information)
        Status = STATUS_END_OF_FILE;
    return set_ntstatus_file(Status);
}

static BOOL Win32Rename(HANDLE hFile, FILE_RENAME_INFO* RenameInfo, DWORD dwBufferSize)
{
    UNICODE_STRING NtPathName;
    BOOL IsConverted = FALSE;
    FILE_RENAME_INFO* RenameBuffer;
    IO_STATUS_BLOCK IoStatusBlock;
    ULONG AllocSize;
    NTSTATUS Status;

    if (dwBufferSize < sizeof(FILE_RENAME_INFO))
    {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }

    /* Names starting with ':' rename a stream and are passed to the kernel as is, any
     * other name is converted to an NT path. Like on Windows, the conversion ignores
     * FileNameLength and relies on the name being null-terminated, and it is done
     * even when FileNameLength is shorter than one character. */
    if (RenameInfo->FileNameLength < sizeof(WCHAR) || RenameInfo->FileName[0] != L':')
    {
        /* Windows 7 uses RtlDosPathNameToNtPathName_U_WithStatus, which XP doesn't have.
         * RtlDosPathNameToNtPathName_U only returns a BOOLEAN, so the reason of a failure is unknown. */
        if (!RtlDosPathNameToNtPathName_U(RenameInfo->FileName, &NtPathName, NULL, NULL))
            return set_ntstatus_file(STATUS_OBJECT_NAME_INVALID);
        IsConverted = TRUE;
    }
    else
    {
        NtPathName.Length = NtPathName.MaximumLength = (USHORT)RenameInfo->FileNameLength;
        NtPathName.Buffer = RenameInfo->FileName;
    }

    AllocSize = NtPathName.Length + sizeof(FILE_RENAME_INFO);
    RenameBuffer = heap_alloc_zero(AllocSize);
    if (RenameBuffer)
    {
        RenameBuffer->ReplaceIfExists = RenameInfo->ReplaceIfExists;
        RenameBuffer->RootDirectory = RenameInfo->RootDirectory;
        RenameBuffer->FileNameLength = NtPathName.Length;
        memcpy(RenameBuffer->FileName, NtPathName.Buffer, NtPathName.Length);
        Status = NtSetInformationFile(hFile, &IoStatusBlock, RenameBuffer, AllocSize, FileRenameInformation);
        heap_free(RenameBuffer);
    }
    else Status = STATUS_NO_MEMORY;

    /* Windows frees the name even when it wasn't converted, i.e. the caller's buffer */
    if (IsConverted)
        RtlFreeUnicodeString(&NtPathName);
    return set_ntstatus_file(Status);
}

static const struct
{
    FILE_INFORMATION_CLASS Class;
    DWORD Size;
} set_info_classes[] =
{
    [FileBasicInfo]          = { FileBasicInformation, sizeof(FILE_BASIC_INFO) },
    [FileDispositionInfo]    = { FileDispositionInformation, sizeof(FILE_DISPOSITION_INFO) },
    [FileAllocationInfo]     = { FileAllocationInformation, sizeof(FILE_ALLOCATION_INFO) },
    [FileEndOfFileInfo]      = { FileEndOfFileInformation, sizeof(FILE_END_OF_FILE_INFO) },
    /* Not supported by XP, the kernel returns STATUS_INVALID_INFO_CLASS */
    [FileIoPriorityHintInfo] = { FileIoPriorityHintInformation, sizeof(FILE_IO_PRIORITY_HINT_INFO) },
};

/***********************************************************************
 *           SetFileInformationByHandle   (kernelbase.@)
 */
BOOL WINAPI SetFileInformationByHandle_XP(HANDLE hFile, FILE_INFO_BY_HANDLE_CLASS InformationByHandleClass,
    LPVOID lpFileInformation, DWORD dwBufferSize)
{
    IO_STATUS_BLOCK IoStatusBlock;

    if (g_native.SetFileInformationByHandle)
        return g_native.SetFileInformationByHandle(hFile, InformationByHandleClass, lpFileInformation, dwBufferSize);

    if (InformationByHandleClass == FileRenameInfo)
        return Win32Rename(hFile, lpFileInformation, dwBufferSize);

    if ((ULONG)InformationByHandleClass >= ARRAYSIZE(set_info_classes) ||
        !set_info_classes[InformationByHandleClass].Class)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (dwBufferSize < set_info_classes[InformationByHandleClass].Size)
    {
        SetLastError(ERROR_BAD_LENGTH);
        return FALSE;
    }
    /* Windows validates the hint before the buffer size, which may read past a too small buffer */
    if (InformationByHandleClass == FileIoPriorityHintInfo &&
        ((FILE_IO_PRIORITY_HINT_INFO*)lpFileInformation)->PriorityHint >= MaximumIoPriorityHintType)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    return set_ntstatus_file(NtSetInformationFile(hFile, &IoStatusBlock, lpFileInformation, dwBufferSize,
        set_info_classes[InformationByHandleClass].Class));
}

/* Input:  handle of C:\1.txt
 * Output: \Device\HarddiskVolume1\1.txt */
static BOOL BasepGetObjectNTName(HANDLE hFile, LPWSTR* pszNameOut)
{
    OBJECT_NAME_INFORMATION* NameBuffer = NULL;
    ULONG AllocSize = MAX_PATH * sizeof(WCHAR) + sizeof(OBJECT_NAME_INFORMATION);
    ULONG ReturnLength;
    NTSTATUS Status;
    USHORT NameLength;

    do
    {
        heap_free(NameBuffer);
        if (!(NameBuffer = heap_alloc(AllocSize)))
            return set_ntstatus_file(STATUS_INSUFFICIENT_RESOURCES);
        ReturnLength = 0;
        Status = NtQueryObject(hFile, ObjectNameInformation, NameBuffer, AllocSize, &ReturnLength);
        /* Only retry with a bigger buffer, otherwise this would loop forever */
        if (Status == STATUS_BUFFER_OVERFLOW && ReturnLength <= AllocSize)
            Status = STATUS_UNSUCCESSFUL;
        AllocSize = ReturnLength;
    } while (Status == STATUS_BUFFER_OVERFLOW);

    if (!NT_SUCCESS(Status))
    {
        heap_free(NameBuffer);
        return set_ntstatus_file(Status);
    }

    /* Move the string to the start of the buffer and null-terminate it */
    NameLength = NameBuffer->Name.Length;
    memmove(NameBuffer, NameBuffer->Name.Buffer, NameLength);
    *pszNameOut = (WCHAR*)NameBuffer;
    (*pszNameOut)[NameLength / sizeof(WCHAR)] = 0;
    return TRUE;
}

/* Input:  handle of C:\1.txt
 * Output: \1.txt
 * Supports FileNameInformation and FileNormalizedNameInformation, but the latter
 * doesn't exist on XP. */
static BOOL BasepGetFileNameInformation(HANDLE hFile, FILE_INFORMATION_CLASS FileInformationClass, LPWSTR* pszNameOut)
{
    FILE_NAME_INFORMATION* NameBuffer = NULL;
    ULONG AllocSize = MAX_PATH * sizeof(WCHAR) + sizeof(FILE_NAME_INFORMATION);
    IO_STATUS_BLOCK IoStatusBlock;
    NTSTATUS Status;
    ULONG NameLength;

    do
    {
        heap_free(NameBuffer);
        if (!(NameBuffer = heap_alloc(AllocSize)))
            return set_ntstatus_file(STATUS_INSUFFICIENT_RESOURCES);
        Status = NtQueryInformationFile(hFile, &IoStatusBlock, NameBuffer, AllocSize, FileInformationClass);
        if (Status == STATUS_BUFFER_OVERFLOW)
        {
            ULONG Needed = NameBuffer->FileNameLength + sizeof(FILE_NAME_INFORMATION);

            /* Only retry with a bigger buffer, otherwise this would loop forever */
            if (Needed <= AllocSize) Status = STATUS_UNSUCCESSFUL;
            AllocSize = Needed;
        }
    } while (Status == STATUS_BUFFER_OVERFLOW);

    if (!NT_SUCCESS(Status))
    {
        heap_free(NameBuffer);
        return set_ntstatus_file(Status);
    }

    /* Move the string to the start of the buffer and null-terminate it */
    NameLength = NameBuffer->FileNameLength;
    memmove(NameBuffer, NameBuffer->FileName, NameLength);
    *pszNameOut = (WCHAR*)NameBuffer;
    (*pszNameOut)[NameLength / sizeof(WCHAR)] = 0;
    return TRUE;
}

static HANDLE open_mount_manager(void)
{
    return CreateFileW(MOUNTMGR_DOS_DEVICE_NAME, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, NULL);
}

/* Input:  \Device\HarddiskVolume1
 * Output: \\?\C: */
static BOOL BasepGetVolumeDosLetterNameFromNTName(const WCHAR* NTName, LPWSTR* pszNameOut)
{
    static const WCHAR MupName[] = L"\\Device\\MUP";
    static const WCHAR LanmanName[] = L"\\Device\\LanmanRedirector";
    static const WCHAR UncPrefix[] = L"\\\\?\\UNC";
    UNICODE_STRING Mup = { sizeof(MupName) - sizeof(WCHAR), sizeof(MupName), (WCHAR*)MupName };
    UNICODE_STRING Lanman = { sizeof(LanmanName) - sizeof(WCHAR), sizeof(LanmanName), (WCHAR*)LanmanName };
    UNICODE_STRING Name;
    HANDLE hDevice;
    MOUNTMGR_TARGET_NAME* QueryInBuffer;
    WCHAR* QueryOutBuffer = NULL;
    DWORD QueryInSize, QueryOutSize;
    BOOL Result = FALSE;

    /* Network paths come through one of the redirectors; both map to the \\?\UNC prefix.
     * NOTE: only tested for direct UNC opens; a drive letter mapped to a share may add a
     * "\;X:..." connection segment that is not handled here. */
    RtlInitUnicodeString(&Name, NTName);
    if (RtlPrefixUnicodeString(&Mup, &Name, TRUE) || RtlPrefixUnicodeString(&Lanman, &Name, TRUE))
    {
        if (!(*pszNameOut = heap_alloc(sizeof(UncPrefix))))
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return FALSE;
        }
        memcpy(*pszNameOut, UncPrefix, sizeof(UncPrefix));
        return TRUE;
    }

    if ((hDevice = open_mount_manager()) == INVALID_HANDLE_VALUE)
        return FALSE;

    QueryInSize = Name.Length + sizeof(MOUNTMGR_TARGET_NAME);
    if (!(QueryInBuffer = heap_alloc(QueryInSize)))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Cleanup;
    }
    QueryInBuffer->DeviceNameLength = Name.Length;
    memcpy(QueryInBuffer->DeviceName, NTName, Name.Length);

    /* The output buffer keeps 4 characters in front of the IOCTL output for the "\\?\" prefix */
    QueryOutSize = MAX_PATH * sizeof(WCHAR) + sizeof(MOUNTMGR_VOLUME_PATHS) + 4 * sizeof(WCHAR);
    for (;;)
    {
        MOUNTMGR_VOLUME_PATHS* QueryOutBody;
        DWORD BytesReturned;

        heap_free(QueryOutBuffer);
        if (!(QueryOutBuffer = heap_alloc(QueryOutSize)))
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            goto Cleanup;
        }

        QueryOutBody = (MOUNTMGR_VOLUME_PATHS*)(QueryOutBuffer + 4);
        Result = DeviceIoControl(hDevice, IOCTL_MOUNTMGR_QUERY_DOS_VOLUME_PATH, QueryInBuffer, QueryInSize,
            QueryOutBody, QueryOutSize - 4 * sizeof(WCHAR), &BytesReturned, NULL);
        if (Result)
        {
            UNICODE_STRING Comparator;

            /* A volume without a drive letter is reported by its GUID name */
            RtlInitUnicodeString(&Comparator, QueryOutBody->MultiSz);
            if (!MOUNTMGR_IS_VOLUME_NAME(&Comparator))
            {
                ULONG BodyLength = QueryOutBody->MultiSzLength;    /* overwritten by the memmove below */

                memcpy(QueryOutBuffer, L"\\\\?\\", 4 * sizeof(WCHAR));
                memmove(QueryOutBody, QueryOutBody->MultiSz, BodyLength);
                QueryOutBuffer[4 + BodyLength / sizeof(WCHAR)] = 0;
                *pszNameOut = QueryOutBuffer;
                QueryOutBuffer = NULL;
            }
            else
            {
                SetLastError(ERROR_PATH_NOT_FOUND);
                Result = FALSE;
            }
            break;
        }
        if (GetLastError() != ERROR_MORE_DATA)
            break;
        QueryOutSize = QueryOutBody->MultiSzLength + sizeof(MOUNTMGR_VOLUME_PATHS) + 4 * sizeof(WCHAR);
    }

Cleanup:
    CloseHandle(hDevice);
    heap_free(QueryOutBuffer);
    heap_free(QueryInBuffer);
    return Result;
}

/* Input:  \Device\HarddiskVolume1
 * Output: \\?\Volume{7a077e11-c496-11e8-9489-806d6172696f} */
static BOOL BasepGetVolumeGUIDFromNTName(const WCHAR* NTName, LPWSTR* pszNameOut)
{
    HANDLE hDevice;
    MOUNTMGR_MOUNT_POINT* QueryInBuffer;
    MOUNTMGR_MOUNT_POINTS* QueryOutBuffer = NULL;    /* note: POINTS, not POINT */
    DWORD QueryInSize, QueryOutSize;
    USHORT NameLength = (USHORT)(wcslen(NTName) * sizeof(WCHAR));
    BOOL Result = FALSE;

    if ((hDevice = open_mount_manager()) == INVALID_HANDLE_VALUE)
        return FALSE;

    QueryInSize = NameLength + sizeof(MOUNTMGR_MOUNT_POINT);
    if (!(QueryInBuffer = heap_alloc_zero(QueryInSize)))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Cleanup;
    }
    QueryInBuffer->DeviceNameOffset = sizeof(MOUNTMGR_MOUNT_POINT);
    QueryInBuffer->DeviceNameLength = NameLength;
    memcpy(QueryInBuffer + 1, NTName, NameLength);

    QueryOutSize = 640 + sizeof(MOUNTMGR_MOUNT_POINTS);
    for (;;)
    {
        DWORD Counter;

        heap_free(QueryOutBuffer);
        if (!(QueryOutBuffer = heap_alloc(QueryOutSize)))
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            goto Cleanup;
        }

        Result = DeviceIoControl(hDevice, IOCTL_MOUNTMGR_QUERY_POINTS, QueryInBuffer, QueryInSize,
            QueryOutBuffer, QueryOutSize, &Counter, NULL);
        if (Result)
        {
            for (Counter = 0; Counter < QueryOutBuffer->NumberOfMountPoints; Counter++)
            {
                MOUNTMGR_MOUNT_POINT* MountPoint = &QueryOutBuffer->MountPoints[Counter];
                UNICODE_STRING Comparator;

                Comparator.Length = MountPoint->SymbolicLinkNameLength;
                Comparator.Buffer = (WCHAR*)((BYTE*)QueryOutBuffer + MountPoint->SymbolicLinkNameOffset);
                if (MOUNTMGR_IS_VOLUME_NAME(&Comparator))
                {
                    WCHAR* FoundGuid = heap_alloc(Comparator.Length + sizeof(WCHAR));

                    if (!(*pszNameOut = FoundGuid))
                    {
                        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                        Result = FALSE;
                        goto Cleanup;
                    }
                    memcpy(FoundGuid, Comparator.Buffer, Comparator.Length);
                    FoundGuid[Comparator.Length / sizeof(WCHAR)] = 0;
                    FoundGuid[1] = L'\\';    /* \??\Volume{...} -> \\?\Volume{...} */
                    goto Cleanup;
                }
            }
            SetLastError(ERROR_NOT_SUPPORTED);
            Result = FALSE;
            break;
        }
        if (GetLastError() != ERROR_MORE_DATA)
            break;
        QueryOutSize = QueryOutBuffer->Size + sizeof(MOUNTMGR_MOUNT_POINTS);
    }

Cleanup:
    CloseHandle(hDevice);
    heap_free(QueryInBuffer);
    heap_free(QueryOutBuffer);
    return Result;
}

/* Emulates FileNormalizedNameInformation, which XP doesn't support, with GetLongPathNameW.
 *
 * NtVolumeName is the NT name of the volume when the caller didn't get a DOS or GUID
 * volume name, VolumePrefix the volume part of the final result (may be NULL).
 * On success *NormalizedName receives the normalized path relative to the volume;
 * if lpszFilePath is too small, it stays NULL and *RequiredSize receives the size
 * the final result needs, including the terminating null. */
static BOOL BasepNormalizePathName(const WCHAR* NtVolumeName, const WCHAR* VolumePrefix, const WCHAR* PathName,
    DWORD cchFilePath, LPWSTR* NormalizedName, DWORD* RequiredSize)
{
    WCHAR* DosVolume = NULL;
    const WCHAR* LookupVolume = VolumePrefix;
    WCHAR* Buffer;
    DWORD BufferLength, LongPathLength, LookupLength;
    BOOL Ret = FALSE;

    *NormalizedName = NULL;
    *RequiredSize = 0;

    /* GetLongPathNameW doesn't understand NT volume names, use a DOS or GUID name instead */
    if (NtVolumeName)
    {
        if (!BasepGetVolumeDosLetterNameFromNTName(NtVolumeName, &DosVolume) &&
            (GetLastError() == ERROR_NOT_ENOUGH_MEMORY || !BasepGetVolumeGUIDFromNTName(NtVolumeName, &DosVolume)))
            return FALSE;
        LookupVolume = DosVolume;
    }
    LookupLength = (DWORD)wcslen(LookupVolume);

    /* Leave room for the path to grow when short names are expanded */
    if (!(Buffer = concat_strings(LookupVolume, PathName, cchFilePath)))
        goto Cleanup;
    BufferLength = LookupLength + (DWORD)wcslen(PathName) + cchFilePath + 1;

    LongPathLength = GetLongPathNameW(Buffer, Buffer, BufferLength);
    if (!LongPathLength)
    {
        heap_free(Buffer);
        goto Cleanup;
    }

    if (LongPathLength >= BufferLength)
    {
        /* LongPathLength includes the terminating null; swap the lookup volume for the real prefix */
        *RequiredSize = LongPathLength - LookupLength + (VolumePrefix ? (DWORD)wcslen(VolumePrefix) : 0);
        heap_free(Buffer);
    }
    else
    {
        /* Strip the volume, leaving the path relative to it */
        memmove(Buffer, Buffer + LookupLength, (LongPathLength - LookupLength + 1) * sizeof(WCHAR));
        *NormalizedName = Buffer;
    }
    Ret = TRUE;

Cleanup:
    heap_free(DosVolume);
    return Ret;
}

/***********************************************************************
 *           GetFinalPathNameByHandleW   (kernelbase.@)
 */
DWORD WINAPI GetFinalPathNameByHandleW_XP(HANDLE hFile, LPWSTR lpszFilePath, DWORD cchFilePath, DWORD dwFlags)
{
    enum { VOLUME_TYPE_NONE, VOLUME_TYPE_GUID, VOLUME_TYPE_NT, VOLUME_TYPE_DOS } VolumeType = VOLUME_TYPE_DOS;
    WCHAR* VolumeName = NULL;      /* NT name of the volume, e.g. \Device\HarddiskVolume1 */
    WCHAR* PathName = NULL;        /* path relative to the volume, e.g. \dir\file.txt */
    WCHAR* VolumePrefix = NULL;    /* volume part of the result, e.g. \\?\C: */
    size_t VolumeLength, PathLength, PrefixLength;
    int FlagCount = 0;
    DWORD Result = 0;

    if (g_native.GetFinalPathNameByHandleW)
        return g_native.GetFinalPathNameByHandleW(hFile, lpszFilePath, cchFilePath, dwFlags);

    if (hFile == INVALID_HANDLE_VALUE)
    {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }

    if (dwFlags & VOLUME_NAME_GUID)
    {
        VolumeType = VOLUME_TYPE_GUID;
        FlagCount++;
    }
    if (dwFlags & VOLUME_NAME_NT)
    {
        VolumeType = VOLUME_TYPE_NT;
        FlagCount++;
    }
    if (dwFlags & VOLUME_NAME_NONE)
    {
        VolumeType = VOLUME_TYPE_NONE;
        FlagCount++;
    }
    if (FlagCount > 1)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }

    /* The object name is the volume name followed by the path, cut the path off */
    if (!BasepGetObjectNTName(hFile, &VolumeName) ||
        !BasepGetFileNameInformation(hFile, FileNameInformation, &PathName))
        goto Cleanup;
    if (PathName[0] != L'\\')
    {
        SetLastError(ERROR_ACCESS_DENIED);
        goto Cleanup;
    }
    VolumeLength = wcslen(VolumeName);
    PathLength = wcslen(PathName);
    if (PathLength >= VolumeLength)
    {
        SetLastError(ERROR_BAD_PATHNAME);
        goto Cleanup;
    }
    VolumeName[VolumeLength - PathLength] = 0;

    switch (VolumeType)
    {
    case VOLUME_TYPE_GUID:
        if (!BasepGetVolumeGUIDFromNTName(VolumeName, &VolumePrefix))
        {
            if (GetLastError() != ERROR_INVALID_FUNCTION)
                SetLastError(ERROR_PATH_NOT_FOUND);
            goto Cleanup;
        }
        break;
    case VOLUME_TYPE_NT:
        VolumePrefix = VolumeName;
        VolumeName = NULL;
        break;
    case VOLUME_TYPE_DOS:
        if (!BasepGetVolumeDosLetterNameFromNTName(VolumeName, &VolumePrefix))
            goto Cleanup;
        break;
    case VOLUME_TYPE_NONE:
        break;
    }

    if (!(dwFlags & FILE_NAME_OPENED))    /* FILE_NAME_NORMALIZED */
    {
        WCHAR* NormalizedName;

        if (!BasepGetFileNameInformation(hFile, FileNormalizedNameInformation, &NormalizedName))
        {
            DWORD Error = GetLastError();
            const WCHAR* NtVolumeName = NULL;
            DWORD RequiredSize;

            /* XP fails here with ERROR_INVALID_PARAMETER (STATUS_INVALID_INFO_CLASS), a 32-bit
             * process on XP x64 with ERROR_INVALID_FUNCTION (STATUS_NOT_IMPLEMENTED from WOW64) */
            if (Error != ERROR_INVALID_PARAMETER && Error != ERROR_INVALID_LEVEL && Error != ERROR_NOT_SUPPORTED &&
                Error != ERROR_INVALID_FUNCTION)
                goto Cleanup;

            if (VolumeType == VOLUME_TYPE_NT)
                NtVolumeName = VolumePrefix;
            else if (VolumeType == VOLUME_TYPE_NONE)
                NtVolumeName = VolumeName;

            if (!BasepNormalizePathName(NtVolumeName, VolumePrefix, PathName, cchFilePath,
                &NormalizedName, &RequiredSize))
                goto Cleanup;

            if (!NormalizedName)
            {
                SetLastError(ERROR_SUCCESS);
                Result = RequiredSize;
                goto Cleanup;
            }
        }
        heap_free(PathName);
        PathName = NormalizedName;
    }

    PrefixLength = VolumePrefix ? wcslen(VolumePrefix) : 0;
    PathLength = wcslen(PathName);
    Result = (DWORD)(PrefixLength + PathLength);
    if (cchFilePath <= Result)
    {
        Result++;
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Cleanup;
    }
    memcpy(lpszFilePath, VolumePrefix, PrefixLength * sizeof(WCHAR));
    memcpy(lpszFilePath + PrefixLength, PathName, (PathLength + 1) * sizeof(WCHAR));

Cleanup:
    heap_free(VolumeName);
    heap_free(PathName);
    heap_free(VolumePrefix);
    return Result;
}

/***********************************************************************
 *           GetFinalPathNameByHandleA   (kernelbase.@)
 */
DWORD WINAPI GetFinalPathNameByHandleA_XP(HANDLE hFile, LPSTR lpszFilePath, DWORD cchFilePath, DWORD dwFlags)
{
    WCHAR* UnicodeBuffer = NULL;
    DWORD cchTry, cchNeed = MAX_PATH * 4;
    UNICODE_STRING UnicodePathName;
    ANSI_STRING AnsiPathName;
    BOOL IsAnsi = AreFileApisANSI();
    NTSTATUS Status;
    DWORD Result;

    if (g_native.GetFinalPathNameByHandleA)
        return g_native.GetFinalPathNameByHandleA(hFile, lpszFilePath, cchFilePath, dwFlags);

    do
    {
        cchTry = cchNeed;
        heap_free(UnicodeBuffer);
        if (!(UnicodeBuffer = heap_alloc(cchTry * sizeof(WCHAR))))
        {
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
        if (!(cchNeed = GetFinalPathNameByHandleW_XP(hFile, UnicodeBuffer, cchTry, dwFlags)))
        {
            heap_free(UnicodeBuffer);
            return 0;
        }
    } while (cchNeed > cchTry);

    RtlInitUnicodeString(&UnicodePathName, UnicodeBuffer);
    if (IsAnsi)
        Status = RtlUnicodeStringToAnsiString(&AnsiPathName, &UnicodePathName, TRUE);
    else
        Status = RtlUnicodeStringToOemString(&AnsiPathName, &UnicodePathName, TRUE);
    heap_free(UnicodeBuffer);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        return 0;
    }

    if (cchFilePath > AnsiPathName.Length)
    {
        memcpy(lpszFilePath, AnsiPathName.Buffer, AnsiPathName.Length);
        lpszFilePath[AnsiPathName.Length] = 0;
        Result = AnsiPathName.Length;
    }
    else
    {
        /* Buffer too small: return the required size, including the terminating null */
        Result = AnsiPathName.Length + 1;
    }

    if (IsAnsi)
        RtlFreeAnsiString(&AnsiPathName);
    else
        RtlFreeOemString(&AnsiPathName);
    return Result;
}

static WCHAR* GetFullPath(LPCWSTR lpFileName)
{
    WCHAR* FilePart;
    WCHAR* FullPathName;
    DWORD FullPathLength = GetFullPathNameW(lpFileName, 0, NULL, &FilePart);

    if (!FullPathLength)
        return NULL;
    if (!(FullPathName = heap_alloc(FullPathLength * sizeof(WCHAR))))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    if (!GetFullPathNameW(lpFileName, FullPathLength, FullPathName, &FilePart))
    {
        heap_free(FullPathName);
        return NULL;
    }
    return FullPathName;
}

/* Length of the root of a full path: "C:" or "\\server\share" (also "\\?\C:") */
static size_t path_root_length(const WCHAR* path)
{
    size_t i, slashes = 0;

    if (path[0] && path[1] == L':') return 2;
    if (path[0] != L'\\' || path[1] != L'\\') return 0;
    for (i = 0; path[i]; i++)
        if (path[i] == L'\\' && ++slashes == 4) return i;
    return i;
}

/* Resolves a symbolic-link target to a full DOS path, interpreting it the way a real
 * symbolic link would: a relative target is relative to the directory of the link,
 * a rooted one ("\dir") to the root of the link's volume. */
static WCHAR* resolve_link_target(LPCWSTR link, LPCWSTR target)
{
    WCHAR *link_full, *combined, *result, *p, *slash = NULL;
    RTL_PATH_TYPE type = RtlDetermineDosPathNameType_U(target);

    /* Absolute targets, and "D:dir", which depends on the current directory of drive D: */
    if (type != RtlPathTypeRelative && type != RtlPathTypeRooted)
        return GetFullPath(target);

    if (!(link_full = GetFullPath(link)))
        return NULL;
    if (type == RtlPathTypeRooted)
    {
        size_t root = path_root_length(link_full);

        if (!root)
        {
            heap_free(link_full);
            return GetFullPath(target);
        }
        link_full[root] = 0;
    }
    else
    {
        for (p = link_full; *p; p++)
            if (*p == L'\\') slash = p;
        if (slash) slash[1] = 0;    /* keep everything up to and including the last backslash */
    }

    combined = concat_strings(link_full, target, 0);
    heap_free(link_full);
    if (!combined)
        return NULL;
    result = GetFullPath(combined);
    heap_free(combined);
    return result;
}

/***********************************************************************
 *           CreateSymbolicLinkW   (kernelbase.@)
 *
 * NOTES
 *  XP's NTFS driver cannot follow IO_REPARSE_TAG_SYMLINK, so a real symbolic
 *  link would be unusable. Instead:
 *   - a directory link is created as a junction (IO_REPARSE_TAG_MOUNT_POINT),
 *     which XP does follow. A junction target is always an absolute local path,
 *     so a relative target is resolved against the link's directory.
 *   - a file link cannot be emulated and fails with ERROR_NOT_SUPPORTED, rather
 *     than creating something that silently doesn't work.
 *  On Vista and later the real function is used instead (see compat.c).
 *  See https://docs.microsoft.com/en-us/windows/win32/fileio/symbolic-links
 */
BOOLEAN WINAPI CreateSymbolicLinkW_XP(LPCWSTR lpSymlinkFileName, LPCWSTR lpTargetFileName, DWORD dwFlags)
{
    HANDLE FileHandle = NULL;
    UNICODE_STRING NtTargetName = { 0 };
    UNICODE_STRING NtSymlinkName = { 0 };
    OBJECT_ATTRIBUTES ObjectAttributes;
    IO_STATUS_BLOCK IoStatusBlock;
    WCHAR* FullTarget = NULL;
    REPARSE_DATA_BUFFER* ReparseBuffer = NULL;
    WCHAR* PathBuffer;
    ULONG ReparseSize;
    USHORT PrintLength;
    BOOLEAN DirCreated = FALSE, Ret = FALSE;
    NTSTATUS Status;

    if (g_native.CreateSymbolicLinkW)
        return g_native.CreateSymbolicLinkW(lpSymlinkFileName, lpTargetFileName, dwFlags);

    if (!lpSymlinkFileName || !lpTargetFileName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }

    /* SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE (Windows 10 developer mode) is
     * accepted and ignored, since XP has no privilege to check anyway. */
    dwFlags &= ~SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
    if (dwFlags & ~SYMBOLIC_LINK_FLAG_DIRECTORY)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!(dwFlags & SYMBOLIC_LINK_FLAG_DIRECTORY))
    {
        /* XP cannot follow file symbolic links; don't create an unusable one */
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }

    /* Build the junction reparse data: substitute name \??\C:\target, print name C:\target */
    if (!(FullTarget = resolve_link_target(lpSymlinkFileName, lpTargetFileName)))
        goto Cleanup;
    if (!RtlDosPathNameToNtPathName_U(FullTarget, &NtTargetName, NULL, NULL))
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        goto Cleanup;
    }
    PrintLength = (USHORT)(wcslen(FullTarget) * sizeof(WCHAR));
    ReparseSize = FIELD_OFFSET(REPARSE_DATA_BUFFER, MountPointReparseBuffer.PathBuffer) +
        NtTargetName.Length + sizeof(WCHAR) + PrintLength + sizeof(WCHAR);
    if (!(ReparseBuffer = heap_alloc_zero(ReparseSize)))
    {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        goto Cleanup;
    }

    ReparseBuffer->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    ReparseBuffer->ReparseDataLength = (USHORT)(ReparseSize - FIELD_OFFSET(REPARSE_DATA_BUFFER, GenericReparseBuffer));
    ReparseBuffer->MountPointReparseBuffer.SubstituteNameOffset = 0;
    ReparseBuffer->MountPointReparseBuffer.SubstituteNameLength = NtTargetName.Length;
    ReparseBuffer->MountPointReparseBuffer.PrintNameOffset = NtTargetName.Length + sizeof(WCHAR);
    ReparseBuffer->MountPointReparseBuffer.PrintNameLength = PrintLength;
    PathBuffer = ReparseBuffer->MountPointReparseBuffer.PathBuffer;
    memcpy(PathBuffer, NtTargetName.Buffer, NtTargetName.Length);
    memcpy((BYTE*)PathBuffer + NtTargetName.Length + sizeof(WCHAR), FullTarget, PrintLength);

    /* A junction is a directory with a reparse point; create the directory first */
    if (!CreateDirectoryW(lpSymlinkFileName, NULL))
        goto Cleanup;
    DirCreated = TRUE;

    if (!RtlDosPathNameToNtPathName_U(lpSymlinkFileName, &NtSymlinkName, NULL, NULL))
    {
        SetLastError(ERROR_PATH_NOT_FOUND);
        goto Cleanup;
    }
    InitializeObjectAttributes(&ObjectAttributes, &NtSymlinkName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    Status = NtCreateFile(&FileHandle, FILE_WRITE_ATTRIBUTES | SYNCHRONIZE, &ObjectAttributes, &IoStatusBlock,
        NULL, FILE_ATTRIBUTE_NORMAL, 0, FILE_OPEN,
        FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT | FILE_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(Status))
    {
        FileHandle = NULL;
        BaseSetLastNTError(Status);
        goto Cleanup;
    }

    Status = NtFsControlFile(FileHandle, NULL, NULL, NULL, &IoStatusBlock, FSCTL_SET_REPARSE_POINT,
        ReparseBuffer, ReparseSize, NULL, 0);
    if (!NT_SUCCESS(Status))
    {
        BaseSetLastNTError(Status);
        goto Cleanup;
    }
    Ret = TRUE;

Cleanup:
    if (FileHandle)
        NtClose(FileHandle);
    if (!Ret && DirCreated)
        RemoveDirectoryW(lpSymlinkFileName);
    heap_free(FullTarget);
    heap_free(ReparseBuffer);
    RtlFreeUnicodeString(&NtTargetName);
    RtlFreeUnicodeString(&NtSymlinkName);
    return Ret;
}

static BOOL Basep8BitStringToDynamicUnicodeString(UNICODE_STRING* UnicodeString, LPCSTR String)
{
    ANSI_STRING AnsiString;
    NTSTATUS Status;

    /* Windows 7 uses RtlInitAnsiStringEx, which XP doesn't have */
    if (strlen(String) >= MAXWORD)
    {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    RtlInitAnsiString(&AnsiString, String);

    if (AreFileApisANSI())
        Status = RtlAnsiStringToUnicodeString(UnicodeString, &AnsiString, TRUE);
    else
        Status = RtlOemStringToUnicodeString(UnicodeString, &AnsiString, TRUE);

    if (Status == STATUS_BUFFER_OVERFLOW)
    {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return FALSE;
    }
    return set_ntstatus_file(Status);
}

/***********************************************************************
 *           CreateSymbolicLinkA   (kernelbase.@)
 */
BOOLEAN WINAPI CreateSymbolicLinkA_XP(LPCSTR lpSymlinkFileName, LPCSTR lpTargetFileName, DWORD dwFlags)
{
    UNICODE_STRING UnicodeSymlink;
    UNICODE_STRING UnicodeTarget;
    BOOLEAN Ret;

    if (g_native.CreateSymbolicLinkA)
        return g_native.CreateSymbolicLinkA(lpSymlinkFileName, lpTargetFileName, dwFlags);

    if (!lpSymlinkFileName || !lpTargetFileName)
    {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (!Basep8BitStringToDynamicUnicodeString(&UnicodeSymlink, lpSymlinkFileName))
        return FALSE;
    if (!Basep8BitStringToDynamicUnicodeString(&UnicodeTarget, lpTargetFileName))
    {
        RtlFreeUnicodeString(&UnicodeSymlink);
        return FALSE;
    }

    /* The conversion null-terminates the strings even though UNICODE_STRING doesn't require it */
    Ret = CreateSymbolicLinkW_XP(UnicodeSymlink.Buffer, UnicodeTarget.Buffer, dwFlags);
    RtlFreeUnicodeString(&UnicodeTarget);
    RtlFreeUnicodeString(&UnicodeSymlink);
    return Ret;
}
