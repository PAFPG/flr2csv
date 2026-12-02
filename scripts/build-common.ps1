function Resolve-RepoPath {
    param([string]$Path)
    if ([IO.Path]::IsPathRooted($Path)) { return $Path }
    return Join-Path $repoRoot $Path
}

function Invoke-BuildCommand {
    param([string]$FilePath, [string[]]$Arguments, [string]$FailureMessage)
    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$FailureMessage Exit code: $LASTEXITCODE" }
}

function Assert-BuildConfiguration {
    if ($BuildType -eq 'unit') { throw 'Unit builds are unsupported: this project has no unit suite.' }
    if ($BuildType -eq 'asan' -and $Compiler -ne 'clang') { throw 'ASan requires -Compiler clang.' }
    if ($BuildType -eq 'asan' -and $Upx -eq 'yes') { throw 'ASan is incompatible with UPX.' }
    if ($Compiler -eq 'TCC' -and $Optimization -ne 'native') {
        throw 'TCC supports only -Optimization native (normal baseline); SIMD profiles require clang.'
    }
    if ($MsvcRuntime -eq 'dynamic' -and ($Compiler -ne 'clang' -or $Toolchain -ne 'msvc')) {
        throw '-MsvcRuntime dynamic requires clang with -Toolchain msvc.'
    }
    if ($Upx -eq 'yes' -and -not (Test-Path -LiteralPath (Join-Path $repoRoot 'build\upx.exe') -PathType Leaf)) {
        throw 'UPX requested but build\upx.exe was not found.'
    }
}

function Resolve-BuildCompiler {
    $variable = if ($Compiler -eq 'TCC') {
        if ($Arch -eq 'win32') { 'TCC_X86' } else { 'TCC_X64' }
    }
    else {
        switch ($Toolchain) {
            'msvc' { 'CLANG_MSVC' }
            'mingw-ucrt' { 'CLANG_MINGW_UCRT' }
            'mingw-msvcrt' { 'CLANG_MINGW_MSVCRT' }
        }
    }
    $configured = [Environment]::GetEnvironmentVariable($variable, 'Process')
    if (-not $configured) { $configured = [Environment]::GetEnvironmentVariable($variable, 'User') }
    $commandName = if ($Compiler -eq 'TCC') { 'tcc.exe' } else { 'clang.exe' }
    if ($configured) {
        if (Test-Path -LiteralPath $configured -PathType Container) {
            foreach ($relative in @($commandName, "bin\$commandName")) {
                $candidate = Join-Path $configured $relative
                if (Test-Path -LiteralPath $candidate -PathType Leaf) { return (Resolve-Path -LiteralPath $candidate).Path }
            }
        }
        $command = Get-Command $configured -CommandType Application -ErrorAction SilentlyContinue
        if ($command) { return $command.Source }
        throw "$variable is invalid: $configured"
    }
    if ($Compiler -eq 'clang' -and $Toolchain -ne 'msvc') { throw "Configure $variable explicitly; MinGW toolchains do not fall back to PATH." }
    $command = Get-Command $commandName -CommandType Application -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    throw "$commandName not found. Configure $variable with configure-compiler-path.ps1."
}

function Get-BuildFlags {
    param([string]$CompilerPath)
    $flags = @('-std=c99', '-D_CRT_SECURE_NO_WARNINGS')
    if ($Compiler -eq 'TCC') {
        $flags += if ($Arch -eq 'win32') { '-m32' } else { '-m64' }
        if ($BuildType -eq 'release') { return $flags + @('-O2', '-DNDEBUG') }
        return $flags + @('-g', '-D_DEBUG')
    }

    $triple = & $CompilerPath -print-target-triple
    if ($LASTEXITCODE -ne 0) { throw "Cannot read clang target from $CompilerPath." }
    $expected = if ($Toolchain -eq 'msvc') { 'windows-msvc' } else { 'windows-gnu' }
    if (($triple -join ' ').Trim() -notlike "*$expected") {
        throw "Target mismatch: $Toolchain requires $expected, compiler reports $triple."
    }
    if ($Toolchain -ne 'msvc') {
        $macros = & $CompilerPath -dM -E -include _mingw.h -x c NUL
        if ($LASTEXITCODE -ne 0) { throw 'Cannot determine the MinGW runtime.' }
        $isUcrt = [bool]($macros -match '^#define _UCRT\b')
        if ($isUcrt -ne ($Toolchain -eq 'mingw-ucrt')) { throw "Runtime mismatch: clang does not match $Toolchain." }
    }

    $cpu = if ($Arch -eq 'win32') { 'i686' } else { 'x86_64' }
    $target = if ($Toolchain -eq 'msvc') { "$cpu-pc-windows-msvc" } else { "$cpu-w64-windows-gnu" }
    $flags += @("--target=$target", '-fuse-ld=lld')
    if ($Toolchain -eq 'msvc') {
        $runtime = if ($MsvcRuntime -eq 'dynamic') { 'dll' } else { 'static' }
        $flags += "-fms-runtime-lib=$runtime"
    }
    else { $flags += '-static' }

    switch ($BuildType) {
        'release' {
            $flags += @('-O3', '-DNDEBUG', '-flto', '-ffunction-sections', '-fdata-sections')
            $flags += if ($Toolchain -eq 'msvc') { @('-Wl,/OPT:REF', '-Wl,/OPT:ICF') } else { @('-Wl,--gc-sections', '-s') }
        }
        'asan' { $flags += @('-O1', '-g', '-fsanitize=address', '-fno-omit-frame-pointer') }
        default { $flags += @('-O0', '-g', '-D_DEBUG') }
    }
    if ($Optimization -eq 'native') { $flags += '-march=native' }
    elseif ($Arch -eq 'win64') {
        $march = switch ($Optimization) { 'sse2' { 'x86-64' } 'sse42' { 'x86-64-v2' } 'avx2' { 'x86-64-v3' } }
        $flags += @("-march=$march", '-mtune=generic')
    }
    else {
        $flags += @('-msse2', '-mfpmath=sse')
        if ($Optimization -eq 'sse42') { $flags += @('-mssse3', '-msse4.2', '-mpopcnt') }
        if ($Optimization -eq 'avx2') { $flags += @('-mavx2', '-mfma', '-mbmi', '-mbmi2') }
    }
    if ($BuildType -eq 'asan') {
        # Fail before changing version metadata when this installation lacks ASan.
        $resourceDir = & $CompilerPath -print-resource-dir
        if ($LASTEXITCODE -ne 0) { throw 'Cannot locate the ASan runtime.' }
        $runtimeDir = Join-Path (($resourceDir -join '').Trim()) 'lib\windows'
        $runtimeArch = if ($Arch -eq 'win32') { 'i386' } else { 'x86_64' }
        $runtimes = @(Get-ChildItem -LiteralPath $runtimeDir -Filter "*asan*$runtimeArch*" -File -ErrorAction SilentlyContinue)
        if ($runtimes.Count -eq 0) { throw "ASan runtime unavailable for $Arch in $runtimeDir." }
        [void](Get-AsanRuntimeFiles $CompilerPath)
    }
    return $flags
}

function Assert-BuildOutput {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf) -or (Get-Item -LiteralPath $Path).Length -eq 0) {
        throw "Compiler did not produce a non-empty executable: $Path"
    }
}

function Get-AsanRuntimeDirectories {
    param([string]$CompilerPath)
    $resourceDir = & $CompilerPath -print-resource-dir
    if ($LASTEXITCODE -ne 0) { throw 'Cannot locate the ASan runtime.' }
    $directories = @((Join-Path (($resourceDir -join '').Trim()) 'lib\windows'))
    $compilerDir = Split-Path -Parent $CompilerPath
    if ($compilerDir) {
        $cpu = if ($Arch -eq 'win32') { 'i686' } else { 'x86_64' }
        $directories += Join-Path (Split-Path -Parent $compilerDir) "$cpu-w64-mingw32\bin"
        if ($Arch -eq 'win64') { $directories += $compilerDir }
    }
    return $directories
}

function Resolve-AsanRuntime {
    param([string]$CompilerPath)
    $runtimeArch = if ($Arch -eq 'win32') { 'i386' } else { 'x86_64' }
    $prefix = if ($Toolchain -eq 'msvc') { '' } else { 'lib' }
    $name = "${prefix}clang_rt.asan_dynamic-$runtimeArch.dll"
    foreach ($directory in (Get-AsanRuntimeDirectories $CompilerPath)) {
        $candidate = Join-Path $directory $name
        if (Test-Path -LiteralPath $candidate -PathType Leaf) { return $candidate }
    }
    throw "ASan runtime DLL unavailable: $name"
}

function Get-AsanRuntimeFiles {
    param([string]$CompilerPath)
    $runtime = Resolve-AsanRuntime $CompilerPath
    $files = @($runtime)
    if ($Toolchain -ne 'msvc') {
        # LLVM-MinGW's sanitizer needs architecture-matching C++/unwind DLLs.
        $directories = @((Split-Path -Parent $runtime)) + @(Get-AsanRuntimeDirectories $CompilerPath)
        foreach ($name in @('libc++.dll', 'libunwind.dll')) {
            $found = $false
            foreach ($directory in $directories) {
                $dependency = Join-Path $directory $name
                if (-not (Test-Path -LiteralPath $dependency -PathType Leaf)) { continue }
                $files += $dependency
                $found = $true
                break
            }
            if (-not $found) { throw "ASan runtime dependency unavailable for ${Arch}: $name" }
        }
    }
    return $files
}

function Copy-AsanRuntime {
    param([string]$CompilerPath, [string]$OutputFile)
    if ($BuildType -ne 'asan') { return }
    foreach ($runtime in (Get-AsanRuntimeFiles $CompilerPath)) {
        $destination = Join-Path (Split-Path -Parent $OutputFile) (Split-Path -Leaf $runtime)
        if ([IO.Path]::GetFullPath($runtime) -ine [IO.Path]::GetFullPath($destination)) {
            Copy-Item -LiteralPath $runtime -Destination $destination -Force
        }
    }
}

function Compress-BuildOutput {
    param([string]$Path)
    if ($Upx -ne 'yes') { return }
    $upxExe = Join-Path $repoRoot 'build\upx.exe'
    $companion = Join-Path (Split-Path -Parent $Path) ("{0}-upx.exe" -f [IO.Path]::GetFileNameWithoutExtension($Path))
    Remove-Item -LiteralPath $companion -Force -ErrorAction SilentlyContinue
    Invoke-BuildCommand $upxExe @('--brute', '-qq', "-o$companion", $Path) 'UPX compression failed.'
    Assert-BuildOutput $companion
    Invoke-BuildCommand $upxExe @('-t', $companion) 'UPX verification failed.'
}
