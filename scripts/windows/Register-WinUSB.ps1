[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param(
    [Parameter(Mandatory)][string]$Snapshot,
    [switch]$Apply,
    [switch]$Undo
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Common.ps1"
$guid = '{1867A0D2-F9B0-490A-B838-A5259C03C73E}'
$before = Get-Content -LiteralPath $Snapshot -Raw | ConvertFrom-Json
$old = @(Select-PublicPair $before.Devices)
$live = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -Match '^USB\\VID_05AC&PID_1905&MI_0[01]\\' |
    ForEach-Object {
        $id = $_.InstanceId
        [pscustomobject]@{
            Id = $id
            Parent = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Parent).Data
            Service = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_Service).Data
        }
    })
$pair = @(Select-PublicPair $live)
$change = @(foreach ($dev in $pair) {
    $original = @($old | Where-Object Id -EQ $dev.Id)
    if ($original.Count -ne 1 -or $original[0].Parent -ne $dev.Parent) { throw 'Snapshot and connected pair differ.' }
    if ($original[0].DeviceInterfaceGUID -or $original[0].DeviceInterfaceGUIDs) {
        throw 'Snapshot already includes an interface GUID. Refusing to replace existing registration.'
    }
    if ($dev.Service -ne 'WinUSB') { throw "Bind Microsoft WinUSB to $($dev.Id) first. See docs/setup.md." }
    $key = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($dev.Id)\Device Parameters"
    $reg = Get-Item -LiteralPath $key
    $names = $reg.GetValueNames()
    if ($names -contains 'DeviceInterfaceGUID') { throw 'Found another interface registration.' }
    if ($names -contains 'DeviceInterfaceGUIDs') {
        $values = @($reg.GetValue('DeviceInterfaceGUIDs'))
        if ($reg.GetValueKind('DeviceInterfaceGUIDs') -ne 'MultiString' -or $values.Count -ne 1 -or $values[0] -ne $guid) {
            throw 'Unexpected GUID list. No changes made.'
        }
        if ($Undo) { $key }
    } elseif (!$Undo) { $key }
})
if (!$change.Count) { Write-Host 'No registration changes needed.'; return }
$action = if ($Undo) { 'Remove the WinMacBridge GUID' } else { 'Register the WinMacBridge GUID' }
$change | ForEach-Object { Write-Host "$action on $_" }
if (!$Apply) { Write-Host 'Preview only. Add -Apply after reviewing these keys.'; return }
if ($PSCmdlet.ShouldProcess(($change -join ', '), $action)) {
    foreach ($key in $change) {
        if ($Undo) {
            Remove-ItemProperty -LiteralPath $key -Name DeviceInterfaceGUIDs
        } else {
            New-ItemProperty -LiteralPath $key -Name DeviceInterfaceGUIDs -PropertyType MultiString -Value @($guid) | Out-Null
        }
    }
    Write-Host 'Reconnect the cable to the same ports before probing.'
}
