[CmdletBinding()]
param(
    [string]$Exe = (Join-Path $PSScriptRoot '..\..\build\Release\WinMacBridge.exe'),
    [string]$Reports = (Join-Path $env:LOCALAPPDATA 'WinMacBridge\reports')
)

$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT') { throw 'Windows is required.' }
$dir = Join-Path $Reports (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
New-Item -ItemType Directory -Path $dir | Out-Null
Write-Host "Private rollback snapshot: $dir"
$devices = @(Get-PnpDevice -PresentOnly | Where-Object InstanceId -Like 'USB\VID_05AC&*')
$rows = @(foreach ($device in $devices) {
    $id = $device.InstanceId
    $props = @{}
    Get-PnpDeviceProperty -InstanceId $id | ForEach-Object { $props[$_.KeyName] = $_.Data }
    $key = "HKLM:\SYSTEM\CurrentControlSet\Enum\$id\Device Parameters"
    $reg = if (Test-Path -LiteralPath $key) { Get-ItemProperty -LiteralPath $key }
    [pscustomobject]@{
        Id = $id
        Name = $device.FriendlyName
        Service = $props.DEVPKEY_Device_Service
        Problem = $props.DEVPKEY_Device_ProblemCode
        Status = $device.Status
        Inf = $props.DEVPKEY_Device_DriverInfPath
        Version = $props.DEVPKEY_Device_DriverVersion
        Parent = $props.DEVPKEY_Device_Parent
        HardwareIds = $props.DEVPKEY_Device_HardwareIds
        DeviceInterfaceGUID = $reg.DeviceInterfaceGUID
        DeviceInterfaceGUIDs = $reg.DeviceInterfaceGUIDs
    }
})
$rows | Format-Table Id, Service, Problem, Inf -AutoSize
$adapters = @(Get-NetAdapter -IncludeHidden | Select-Object Name, InterfaceDescription, InterfaceGuid,
    ifIndex, Status, DriverVersion, PnPDeviceID)
$adapters | Where-Object InterfaceDescription -Match 'TAP|Virtual|Wintun' | Format-Table -AutoSize
$state = [ordered]@{
    OS = Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber, OSArchitecture
    Devices = $rows
    Adapters = $adapters
    IPv4 = @(Get-NetIPAddress -AddressFamily IPv4 | Select-Object InterfaceIndex, IPAddress, PrefixLength, PrefixOrigin)
    Routes = @(Get-NetRoute -AddressFamily IPv4 | Select-Object InterfaceIndex, DestinationPrefix, NextHop, RouteMetric)
    Interfaces = @(Get-NetIPInterface -AddressFamily IPv4 | Select-Object InterfaceIndex, Dhcp, NlMtu, InterfaceMetric)
    DNS = @(Get-DnsClientServerAddress -AddressFamily IPv4 | Select-Object InterfaceIndex, ServerAddresses)
    Tools = @(Get-Command cmake, cl, ninja, msbuild, git, iperf3 -ErrorAction SilentlyContinue | Select-Object Name, Source)
}
$state | ConvertTo-Json -Depth 7 | Set-Content -LiteralPath (Join-Path $dir 'before.json') -Encoding UTF8
if (!(Test-Path -LiteralPath $Exe -PathType Leaf)) {
    Write-Warning 'Build the executable or pass -Exe to include the hub descriptor report.'
    return
}
& $Exe --inspect | Tee-Object -FilePath (Join-Path $dir 'usb.txt')
if ($LASTEXITCODE) { throw 'Descriptor inspection failed. Stop before changing bindings.' }
