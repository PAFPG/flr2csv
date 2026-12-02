[CmdletBinding()]
param(
    [ValidateSet('no', 'yes')]
    [string]$Upx = 'no',
    [string]$OutputPath = 'dist',
    [switch]$RunReleaseTests,
    [ValidateSet('none', 'smoke')]
    [string]$E2E = 'smoke'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = $PSScriptRoot
Set-Location -LiteralPath $repoRoot
$e2eRoot = $repoRoot
if ($E2E -eq 'smoke' -and $PSBoundParameters.ContainsKey('E2E') -and
    (Split-Path -Leaf (Split-Path -Parent $repoRoot)) -eq 'private') {
    $e2eRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot "..\..\github\$(Split-Path -Leaf $repoRoot)"))
}
$e2eScript = Join-Path $e2eRoot 'scripts\test-e2e.ps1'
if ($E2E -eq 'smoke' -and -not (Test-Path -LiteralPath $e2eScript -PathType Leaf)) {
    throw "Release E2E smoke runner was not found: $e2eScript"
}

. (Join-Path $repoRoot 'scripts\version-common.ps1')
Invoke-VersionedAction -RepoRoot $repoRoot -GeneratedPaths 'include\flr2csv_version.h' -Action {
param($releaseMetadata)
. (Join-Path $repoRoot 'scripts\build-common.ps1')
$BuildType = 'release'
$Compiler = 'clang'
$Arch = 'win64'
$Optimization = 'sse2'
$Toolchain = 'mingw-ucrt'
$MsvcRuntime = 'static'
Assert-BuildConfiguration
$compilerPath = Resolve-BuildCompiler
[void](Get-BuildFlags $compilerPath)
$destination = if ([IO.Path]::IsPathRooted($OutputPath)) { $OutputPath } else { Join-Path $repoRoot $OutputPath }
New-Item -ItemType Directory -Path $destination -Force | Out-Null
$variants = @(
    @{ Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse2'; Name = 'flr2csv.exe' },
    @{ Toolchain = 'mingw-msvcrt'; Arch = 'win32'; Optimization = 'sse2'; Name = 'flr2csv-win32.exe' },
    @{ Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'sse42'; Name = 'flr2csv-sse42.exe' },
    @{ Toolchain = 'mingw-ucrt'; Arch = 'win64'; Optimization = 'avx2'; Name = 'flr2csv-avx2.exe' }
)
# Only exact filenames owned by this release script may be removed.
foreach ($name in @('flr2csv-dll-crt.exe', 'flr2csv-static-crt.exe', 'flr2csv-release-win32-sse2.exe', 'flr2csv-release-win64-sse2.exe', 'flr2csv-release-win64-sse42.exe', 'flr2csv-release-win64-avx2.exe')) {
    foreach ($file in @($name, ($name -replace '\.exe$', '-upx.exe'))) {
        Remove-Item -LiteralPath (Join-Path $destination $file) -Force -ErrorAction SilentlyContinue
    }
}
$assets = [Collections.Generic.List[string]]::new()
$notes = @('# FLR2CSV Release Assets', '', 'All executables use clang and -O3 -flto: mingw-ucrt for Win64, mingw-msvcrt for Win32. flr2csv.exe is the Win64/SSE2 baseline.', '', '| File | Architecture | Toolchain | Optimization |', '| --- | --- | --- | --- |')
foreach ($variant in $variants) {
    $target = Join-Path $destination $variant.Name
    if ($Upx -eq 'no') {
        Remove-Item -LiteralPath ($target -replace '\.exe$', '-upx.exe') -Force -ErrorAction SilentlyContinue
    }
    & (Join-Path $repoRoot 'build.ps1') -BuildType release -Compiler clang -Arch $variant.Arch -Optimization $variant.Optimization -Toolchain $variant.Toolchain -Upx $Upx -OutputPath $target -VersionMetadata $releaseMetadata
    Assert-VersionIdentity -ExePath $target -Metadata $releaseMetadata
    if ($Upx -eq 'yes') {
        Assert-VersionIdentity -ExePath ($target -replace '\.exe$', '-upx.exe') -Metadata $releaseMetadata
    }
    $assets.Add($variant.Name)
    $notes += "| ``$($variant.Name)`` | $($variant.Arch) | $($variant.Toolchain) | $($variant.Optimization) |"
    if ($Upx -eq 'yes') { $assets.Add(($variant.Name -replace '\.exe$', '-upx.exe')) }
}
if ($E2E -eq 'smoke') {
    $baselineExe = Join-Path $destination 'flr2csv.exe'
    Write-Host "[release] Running host E2E smoke from $e2eRoot against $baselineExe"
    & $e2eScript -ExecutablePath $baselineExe
}
else {
    Write-Host '[release] Skipping host E2E tests (none selected)'
}
Set-Content -LiteralPath (Join-Path $destination 'releases.md') -Value $notes -Encoding utf8
$assets.Add('releases.md')
$manifestPath = Join-Path $repoRoot 'release-packages.psd1'
$manifest = Import-PowerShellDataFile -LiteralPath $manifestPath
foreach ($pattern in ($manifest.Common | Where-Object { $_ -ne 'releases.md' })) {
    $files = @(Get-Item -Path (Join-Path $repoRoot $pattern) -Force | ForEach-Object {
        if ($_.PSIsContainer) { Get-ChildItem -LiteralPath $_.FullName -File -Recurse -Force }
        else { $_ }
    })
    if ($files.Count -eq 0) { throw "No release assets match: $pattern" }
    foreach ($file in $files) {
        $relativePath = $file.FullName.Substring($repoRoot.Length + 1)
        $outputFile = Join-Path $destination $relativePath
        New-Item -ItemType Directory -Path (Split-Path -Parent $outputFile) -Force | Out-Null
        if ($file.FullName -ne [IO.Path]::GetFullPath($outputFile)) {
            Copy-Item -LiteralPath $file.FullName -Destination $outputFile -Force
        }
        $assets.Add($relativePath)
    }
}
$packages = @(& (Join-Path $repoRoot 'scripts\package-release.ps1') `
    -SourcePath $destination -ManifestPath $manifestPath -BuildNumber $releaseMetadata.BuildNumber -IncludeUpx:($Upx -eq 'yes'))
foreach ($package in $packages) { $assets.Add($package.Name) }
if ($RunReleaseTests) {
    $baselineName = "flr2csv-$($releaseMetadata.BuildNumber).zip"
    $baseline = $packages | Where-Object { $_.Name -eq $baselineName }
    if (-not $baseline) { throw "Baseline release package was not generated: $baselineName" }

    $fixtureStage = Join-Path (Get-Item -LiteralPath $destination).FullName ('.smoke-fixtures-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $fixtureStage | Out-Null
    try {
        foreach ($name in @('smoke.flr', 'smoke.expected')) {
            Copy-Item -LiteralPath (Join-Path $repoRoot "tests\fixtures\$name") -Destination $fixtureStage
        }
        & (Join-Path $repoRoot 'scripts\invoke-sandbox-smoke.ps1') `
            -PackagePath $baseline.FullName `
            -TestScript (Join-Path $repoRoot 'scripts\test-e2e.ps1') `
            -FixturePath $fixtureStage
    }
    finally {
        Remove-Item -LiteralPath $fixtureStage -Recurse -Force
    }
}
$checksums = foreach ($name in ($assets | Sort-Object)) {
    '{0} *{1}' -f (Get-FileHash -LiteralPath (Join-Path $destination $name) -Algorithm SHA256).Hash.ToLowerInvariant(), $name
}
Set-Content -LiteralPath (Join-Path $destination 'SHA256SUMS.txt') -Value $checksums -Encoding ascii
Write-Host "[release] Four clang/MinGW variants verified (Win64 UCRT, Win32 MSVCRT) in $destination"
}
