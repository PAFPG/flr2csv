[CmdletBinding(DefaultParameterSetName = 'Host')]
param(
    [Parameter(ParameterSetName = 'Host', Position = 0)]
    [string]$ExecutablePath = 'flr2csv.exe',
    [Parameter(ParameterSetName = 'Guest', Mandatory = $true)]
    [string]$PackageRoot,
    [Parameter(ParameterSetName = 'Guest', Mandatory = $true)]
    [string]$FixtureRoot,
    [Parameter(ParameterSetName = 'Guest', Mandatory = $true)]
    [string]$WorkRoot
)

$ErrorActionPreference = 'Stop'
if ($PSCmdlet.ParameterSetName -eq 'Guest') {
    $ExecutablePath = Join-Path $PackageRoot 'flr2csv.exe'
}
else {
    $repoRoot = Split-Path -Parent $PSScriptRoot
    if (-not [IO.Path]::IsPathRooted($ExecutablePath)) { $ExecutablePath = Join-Path $repoRoot $ExecutablePath }
    $FixtureRoot = Join-Path $repoRoot 'tests\fixtures'
    $WorkRoot = $PSScriptRoot
}
$output = Join-Path $WorkRoot ("smoke-{0}.csv" -f [guid]::NewGuid().ToString('N'))
try {
    & $ExecutablePath (Join-Path $FixtureRoot 'smoke.flr') $output
    if ($LASTEXITCODE -ne 0) { throw "Smoke test failed with exit code $LASTEXITCODE." }
    $expected = Join-Path $FixtureRoot 'smoke.expected'
    if ((Get-FileHash -LiteralPath $output).Hash -ne (Get-FileHash -LiteralPath $expected).Hash) {
        throw 'Sorted and quoted CSV differs from the expected fixture.'
    }
    Write-Host '[test] Sample conversion OK'
}
finally { Remove-Item -LiteralPath $output -Force -ErrorAction SilentlyContinue }
