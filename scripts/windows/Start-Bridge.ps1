[CmdletBinding()]
param(
    [Parameter(Mandatory)][guid]$TapGuid,
    [string]$Exe = (Join-Path $PSScriptRoot '..\..\build\Release\WinMacBridge.exe'),
    [switch]$Retry
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Common.ps1"
$nic = Get-DedicatedTap $TapGuid
if ($nic.Status -ne 'Disconnected') { throw 'Use an enabled, disconnected, dedicated TAP adapter.' }
$ip = Get-NetIPInterface -InterfaceIndex $nic.ifIndex -AddressFamily IPv4
if ($ip.Dhcp -ne 'Enabled' -or $ip.NlMtu -ne 1500) { throw 'TAP must use DHCP and MTU 1500.' }
$arguments = @('--run', $TapGuid.ToString('B'))
if ($Retry) { $arguments += '--retry' }
& $Exe @arguments
if ($LASTEXITCODE) { throw "Bridge exited with status $LASTEXITCODE." }
