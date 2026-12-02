# Building flr2csv

Run commands from the repository root.

## Native Linux CLI

Install GNU make and a C11 compiler (e.g. `build-essential` on Debian/WSL).
From the repository root:

```sh
make                         # or make CC=clang
./build/linux/flr2csv --version
./build/linux/flr2csv tests/fixtures/smoke.flr build/linux/example.csv
make check                   # compare sorted, quoted CSV byte-for-byte
```

This builds a native executable, not a Windows binary run via Wine. It uses
POSIX terminal detection and the committed version header; no PowerShell or
build-number reservation is required. `make clean` removes the executable and
smoke-test output. Linux binaries are not packaged or published by `release.ps1`.

## Windows compiler setup

Compilers are selected through `CLANG_MSVC`, `CLANG_MINGW_UCRT`,
`CLANG_MINGW_MSVCRT`, `TCC_X86`, and `TCC_X64`. Set them with:

```powershell
.\configure-compiler-path.ps1 -CompilerTarget msvc -CompilerPath C:\path\to\clang.exe
.\configure-compiler-path.ps1 -CompilerTarget mingw-ucrt -CompilerPath C:\path\to\llvm-mingw\bin\clang.exe
.\configure-compiler-path.ps1 -CompilerTarget tcc-x64 -CompilerPath C:\path\to\tcc.exe
```

Or run `Configure: Compiler paths`. Builds read process environment first, then
saved user environment, so configuration is available immediately when no process
override exists. An older process value takes precedence until removed or the
terminal is restarted. Invalid configured paths fail instead of falling back.
MinGW requires its explicit variable; only MSVC clang and TCC can use `PATH`.
Clang target and MinGW CRT are checked against the requested toolchain.

## Build commands

Development build using TCC:

```powershell
.\build.ps1
```

Optimized release build using Clang:

```powershell
.\build.ps1 -BuildType release -Compiler clang
```

Each successful standalone Windows build increments the shared `BuildNumber` from
`version.psd1` and regenerates the version header. A release reserves one number
for all variants. Only release builds embed `resources\icon.ico` and version
resources via the native Windows API before optional UPX compression. No
external resource editor is needed.

## Release bundle

Build and smoke-test the release bundle:

```powershell
.\release.ps1
```

The bundle contains exactly four clang/MinGW variants, using UCRT for Win64 and
MSVCRT for Win32. Configure both `CLANG_MINGW_UCRT` and `CLANG_MINGW_MSVCRT`:
`flr2csv.exe`
(Win64/SSE2), `flr2csv-win32.exe` (Win32/SSE2/MSVCRT), `flr2csv-sse42.exe`, and
`flr2csv-avx2.exe` (Win64). Each variant's version is verified. `LICENSE.md`,
`releases.md`, and `SHA256SUMS.txt` are included. `release.ps1` accepts
`-OutputPath` (default `dist`) and preserves unrelated output-directory files.

The VS Code `Release` task prompts for host E2E (`none` or `smoke`, default
`smoke`) and separately for Windows Sandbox (`no` or `yes`, default `no`).
The task passes `-Upx yes` (requires `build\upx.exe`); direct invocation
still defaults to no compression.

Before packaging, `-E2E smoke` runs the newly built, uncompressed Win64/SSE2
`flr2csv.exe` from the initiating checkout on `tests\fixtures\smoke.flr` and
compares the output to the exact CSV oracle. An explicit `-E2E smoke` from
`private\flr2csv` uses the runner and fixture in `github\flr2csv`; omitting
`-E2E` uses the identical local smoke suite. There is no separate private
suite. Use `-E2E none` to skip host E2E without changing Sandbox behavior.

To test the packaged executable in Windows Sandbox, enable the Windows Sandbox
feature on the host and select `yes` or run:

```powershell
.\release.ps1 -RunReleaseTests
```

After packaging, `-RunReleaseTests` runs the same conversion and exact CSV
comparison in Sandbox against the newly built `dist\flr2csv-<build_number>.zip`
(non-UPX Win64/SSE2, even
with `-Upx yes`). Only the two synthetic smoke fixture files are staged for the
guest. A Sandbox test failure stops the release before it writes checksums.

## Build parameters

In order: `BuildType`, `Compiler`, `Arch`, `Optimization`, `Toolchain`,
`MsvcRuntime`, `Upx`, `OutputPath`; the project-specific `Sources` array can
select alternate C inputs.

| Parameter | Values (default first) |
| --- | --- |
| `BuildType` | `dev`, `release`, `memwatch`, `unit`, `asan` |
| `Compiler` | `TCC`, `clang` |
| `Arch` | `win64`, `win32` |
| `Optimization` | `native`, `sse2`, `sse42`, `avx2` |
| `Toolchain` | `mingw-ucrt`, `msvc`, `mingw-msvcrt` |
| `MsvcRuntime` | `static`, `dynamic` |
| `Upx` | `no`, `yes` |
| `OutputPath` | Optional repository-relative or absolute executable path |

TCC supports dev, release, and MEMWATCH; `native` means its normal baseline,
and non-native CPU profiles are rejected. `Toolchain` is ignored for TCC.
Clang honors architecture/CPU profiles in every build type and uses lld.
`MsvcRuntime dynamic` requires clang/MSVC; static/dynamic explicitly select
`-fms-runtime-lib=static`/`dll`. MinGW uses its selected CRT.
Default outputs are `flr2csv.exe`, `flr2csv-release.exe`,
`flr2csv-memwatch.exe`, and `flr2csv-asan.exe`.

ASan requires clang and an installed architecture-matching sanitizer runtime;
the runtime DLL is copied next to the executable. MinGW also requires and stages
matching-architecture `libc++.dll` and `libunwind.dll`, including the Win32
target-prefix installation directory. ASan rejects UPX.
There is no unit suite, so `-BuildType unit` reports unsupported rather than
running a smoke test as a unit test. `-Upx yes` requires `build\upx.exe` and
creates a verified `-upx.exe` companion, never replacing the original.

## Validation and tasks

```powershell
.\scripts\test-e2e.ps1
.\scripts\test-e2e.ps1 -ExecutablePath .\dist\flr2csv.exe
```

The runner defaults to the checkout's root `flr2csv.exe` and accepts absolute
or repository-relative executable paths.

The equivalent VS Code tasks are `Test: E2E` and the build tasks; default build
is `Build: tcc (dev)`.
The interactive `Build` task prompts for all eight common parameters. Leave the
output path empty to use the profile default. Values are passed as environment
data, preserving spaces and PowerShell metacharacters in output paths.

To repackage staged variants without advancing the build number, run
`.\scripts\package-release.ps1 -SourcePath dist -BuildNumber <number> [-IncludeUpx]`.
The [package manifest](../release-packages.psd1) controls the ZIP contents.
Use `scripts\test-version.ps1` and `scripts\test-windows-resources.ps1` in
PowerShell to verify version metadata and post-link resource updates.
