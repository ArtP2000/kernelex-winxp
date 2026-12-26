# kernelex

kernelex is a compatibility DLL for Windows. On Windows XP, it supports the 32-bit (x86) edition only. The DLL also runs on newer versions of Windows, where it resolves and calls native Win32 implementations at runtime. It falls back to its own implementations when the required native functions are unavailable.

kernelex forwards other named exports from an XP-era `kernel32.dll` export table to the system `kernel32.dll`. The DLL links without the C runtime and imports only `kernel32.dll` and `ntdll.dll`.

The backports cover SRW locks, condition variables, one-time initialization, fiber-local storage, file information and path APIs, symbolic link creation, and string comparison. The DLL also wraps APIs such as `GetProcAddress` and `LoadLibraryEx` for compatibility with code written for newer Windows versions. See [Source.def](Source.def) for the functions implemented by kernelex.

## Build

Install Visual Studio 2019 or a newer Visual Studio version with the **Desktop development with C++** workload, the MSVC **v142** build tools, and a **Windows 10 SDK**.

Open [kernelex.sln](kernelex.sln) in Visual Studio and build the solution, or run the following from a Visual Studio Developer Command Prompt at the project root.

```bat
msbuild kernelex.sln /p:Configuration=Release /p:Platform=x86
```

The x86 build puts `kernelex.dll` and `kxtest.exe` in `Release\`. Use this build for Windows XP. The solution also includes an x64 build configuration, which puts its Release outputs in `x64\Release\`. The solution supports the `Debug` configuration as well.

Applications can load the DLL by its filename, `kernelex.dll`, and resolve its exports with `GetProcAddress`. Use a DLL that matches the application's architecture.

## Run the tests

For the x86 Release build, run these commands from the project root.

```bat
Release\kxtest.exe
Release\kxtest.exe -native
```

By default, the test runner sets `KERNELEX_FORCE_XP=1` before loading the DLL, so it exercises the XP implementations even on newer Windows. To test native dispatch, make sure `KERNELEX_FORCE_XP` is unset in your shell and run with `-native`.

The synchronization stress test runs for three seconds by default. Use `-s <seconds>` to change the duration or `-s 0` to skip it. The runner loads `kernelex.dll` from beside the executable by default. Pass a DLL path to test a different build.

## Regenerate the export table

The build uses the `forwards.c` included in the repository. To regenerate it, put a local copy of the 32-bit Windows XP `kernel32.dll` in `original\kernel32.dll` and run the script below from the project root.

```powershell
powershell -NoProfile -ExecutionPolicy RemoteSigned -File .\tools\gen_forwards.ps1
```

Use `-Dll <path>` to read another reference DLL. The script uses Visual Studio's `dumpbin` to read named exports and omits the functions already listed in `Source.def`.

## Acknowledgments

Parts of the implementation draw on Wine and [xpext](https://github.com/zeroclear/xpext). See the individual source files for attribution and license notices.
