[CmdletBinding()]
param(
    [ValidateSet('dev', 'release', 'memwatch', 'unit', 'asan')]
    [string]$BuildType = 'dev',
    [ValidateSet('TCC', 'clang')]
    [string]$Compiler = 'TCC',
    [ValidateSet('win32', 'win64')]
    [string]$Arch = 'win64',
    [ValidateSet('native', 'sse2', 'sse42', 'avx2')]
    [string]$Optimization = 'native',
    [ValidateSet('msvc', 'mingw-ucrt', 'mingw-msvcrt')]
    [string]$Toolchain = 'mingw-ucrt',
    [ValidateSet('static', 'dynamic')]
    [string]$MsvcRuntime = 'static',
    [ValidateSet('no', 'yes')]
    [string]$Upx = 'no',
    [string]$OutputPath,
    [string[]]$Sources = @('src\flr2csv.c'),
    [hashtable]$VersionMetadata
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
Set-Location -LiteralPath $repoRoot
. (Join-Path $repoRoot 'scripts\build-common.ps1')
Assert-BuildConfiguration
$compilerPath = Resolve-BuildCompiler
$compileFlags = @(Get-BuildFlags -CompilerPath $compilerPath)

if (-not $OutputPath) {
    $suffix = if ($BuildType -eq 'dev') { '' } else { "-$BuildType" }
    $OutputPath = "flr2csv$suffix.exe"
}
$resolvedOutputPath = Resolve-RepoPath $OutputPath
$sourcePaths = @($Sources | ForEach-Object {
    $path = Resolve-RepoPath $_
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { throw "Source file not found: $path" }
    $path
})
$compileFlags += @('-I', (Join-Path $repoRoot 'include'))
$flavor = if ($BuildType -eq 'release') { 'RELEASE' } else { 'DEBUG' }
$architecture = if ($Arch -eq 'win32') { 'X86' } else { 'X64' }
$compileFlags += @("-DFLR2CSV_BUILD_FLAVOR_$flavor", "-DFLR2CSV_BUILD_ARCH_$architecture", "-DFLR2CSV_BUILD_OPT_$($Optimization.ToUpperInvariant())")
if ($BuildType -eq 'memwatch') {
    $memwatchSource = [IO.Path]::GetFullPath((Join-Path $repoRoot 'src\memwatch.c'))
    $sourcePaths = @($sourcePaths | Where-Object { [IO.Path]::GetFullPath($_) -ine $memwatchSource })
    $compileFlags += @('-DMEMWATCH', '-DMW_STDIO')
}

$outputDirectory = Split-Path -Parent $resolvedOutputPath
New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
$versionHeader = Join-Path $repoRoot 'include\flr2csv_version.h'
. (Join-Path $repoRoot 'scripts\version-common.ps1')
Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'include\flr2csv_version.h' -Metadata $VersionMetadata -Action {
    param($metadata)
    Write-VersionHeader -Path $versionHeader -Metadata $metadata -Prefix 'FLR2CSV'
    Remove-Item -LiteralPath $resolvedOutputPath -Force -ErrorAction SilentlyContinue
    if ($BuildType -eq 'memwatch') {
        # Do not force-include MEMWATCH's public header into its implementation.
        $memwatchObject = Join-Path $outputDirectory ("memwatch-{0}.obj" -f [guid]::NewGuid().ToString('N'))
        try {
            Invoke-BuildCommand $compilerPath ($compileFlags + @('-c', 'src\memwatch.c', '-o', $memwatchObject)) 'MEMWATCH runtime compilation failed.'
            $arguments = $compileFlags + @('-include', (Join-Path $repoRoot 'include\memwatch_force_include.h')) + $sourcePaths + @($memwatchObject, '-o', $resolvedOutputPath)
            Invoke-BuildCommand $compilerPath $arguments 'Compilation failed.'
        }
        finally { Remove-Item -LiteralPath $memwatchObject -Force -ErrorAction SilentlyContinue }
    }
    else {
        Invoke-BuildCommand $compilerPath ($compileFlags + $sourcePaths + @('-o', $resolvedOutputPath)) 'Compilation failed.'
    }
    Assert-BuildOutput $resolvedOutputPath
    Copy-AsanRuntime $compilerPath $resolvedOutputPath
    if ($BuildType -eq 'release') {
        Set-VersionResource -RepoRoot $repoRoot -ExePath $resolvedOutputPath -Metadata $metadata
    }
    Compress-BuildOutput $resolvedOutputPath
}
Write-Host "[build] OK: $resolvedOutputPath ($BuildType, $Compiler, $Arch/$Optimization)"
