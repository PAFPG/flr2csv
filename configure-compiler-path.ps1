param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('msvc', 'mingw-ucrt', 'mingw-msvcrt', 'tcc-x86', 'tcc-x64')]
    [string]$CompilerTarget,

    [Parameter(Mandatory = $true)]
    [string]$CompilerPath
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $CompilerPath -PathType Leaf)) {
    throw "Compiler executable not found: $CompilerPath"
}

$resolvedPath = (Resolve-Path -LiteralPath $CompilerPath).Path
$isTcc = $CompilerTarget.StartsWith('tcc-', [System.StringComparison]::OrdinalIgnoreCase)
$expectedExecutable = if ($isTcc) { 'tcc.exe' } else { 'clang.exe' }
if ([System.IO.Path]::GetFileName($resolvedPath) -ine $expectedExecutable) {
    throw "Expected a $expectedExecutable file, got: $resolvedPath"
}

if (-not $isTcc) {
    $tripleOutput = & $resolvedPath -print-target-triple
    if ($LASTEXITCODE -ne 0) {
        throw "Could not read the target triple from: $resolvedPath"
    }
    $targetTriple = ($tripleOutput | Select-Object -First 1).Trim()
    $expectedTarget = if ($CompilerTarget -eq 'msvc') { 'windows-msvc' } else { 'windows-gnu' }
    if (-not $targetTriple.EndsWith($expectedTarget, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Target mismatch: $CompilerTarget requires '$expectedTarget', but '$resolvedPath' reports '$targetTriple'."
    }
}

$environmentVariable = switch ($CompilerTarget) {
    'msvc' { 'CLANG_MSVC' }
    'mingw-ucrt' { 'CLANG_MINGW_UCRT' }
    'mingw-msvcrt' { 'CLANG_MINGW_MSVCRT' }
    'tcc-x86' { 'TCC_x86' }
    'tcc-x64' { 'TCC_x64' }
}

[System.Environment]::SetEnvironmentVariable(
    $environmentVariable,
    $resolvedPath,
    [System.EnvironmentVariableTarget]::User
)

Write-Host "[configure] $environmentVariable = $resolvedPath"
Write-Host '[configure] Build scripts read process then user environment; no terminal restart is required unless a process override exists.'
