[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Snapshot,
    [switch]$Apply
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Common.ps1"
if (Get-Process WinMacBridge -ErrorAction SilentlyContinue) { throw 'Stop the bridge first.' }
$before = Get-Content -LiteralPath $Snapshot -Raw | ConvertFrom-Json
Select-PublicPair $before.Devices | Format-Table Id, Service, Inf, Problem -AutoSize
& "$PSScriptRoot\Register-WinUSB.ps1" -Snapshot $Snapshot -Undo -Apply:$Apply
Write-Host 'Restore only the two listed child bindings in Device Manager. See docs/rollback.md.'
Write-Host 'No driver packages, adapters, certificates, or personal snapshots have been removed.'
