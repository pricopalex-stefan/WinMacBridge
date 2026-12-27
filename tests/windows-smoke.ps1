# For an isolated Windows runner without the target device.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'build\Release\WinMacBridge.exe'
if (!(Test-Path -LiteralPath $exe)) { throw 'Build the Windows executable first.' }
$dir = Join-Path ([IO.Path]::GetTempPath()) ([guid]::NewGuid().ToString())
& "$root\scripts\windows\Diagnose.ps1" -Reports $dir -Exe (Join-Path $dir 'missing.exe')
$snapshot = Get-ChildItem $dir -Recurse -Filter before.json
$report = Get-Content -Raw -LiteralPath $snapshot.FullName | ConvertFrom-Json
if (!$report.OS.BuildNumber -or !$report.Adapters.Count) { throw 'Incomplete Windows snapshot.' }
foreach ($option in @('--inspect', '--probe', '--run', '--connect')) {
    & $exe $option
    if ($LASTEXITCODE -ne 1) { throw "Unexpected result for $option on an isolated runner." }
}
Write-Host 'Read-only snapshot and missing-hardware exits verified.'
exit 0
