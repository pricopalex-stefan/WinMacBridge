$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$files = Get-ChildItem (Join-Path $root 'scripts/windows') -Filter '*.ps1'
foreach ($file in $files) {
    $issues = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile($file.FullName, [ref]$null, [ref]$issues)
    if ($issues) { throw ($issues | Out-String) }
}
Write-Host "Parsed $($files.Count) PowerShell files."

. (Join-Path $root 'scripts/windows/Common.ps1')
function Expect-Rejection([scriptblock]$Test) {
    try { & $Test } catch { return }
    throw "Should have rejected: $Test"
}
function New-TestDevice([string]$Number, [string]$Parent = 'A') {
    [pscustomobject]@{
        Id = "USB\VID_05AC&PID_1905&MI_$Number\FAKE"
        Parent = "USB\VID_05AC&PID_1905\$Parent"
        Service = 'WinUSB'
    }
}
$control = New-TestDevice '00'
$data = New-TestDevice '01'
$aux = New-TestDevice '03'
if (@(Select-PublicPair @($control, $data, $aux)).Count -ne 2) { throw 'Auxiliary filtering failed.' }
Expect-Rejection { Select-PublicPair @($control, $aux) }
Expect-Rejection { Select-PublicPair @($control, $data, $data) }
Expect-Rejection { Select-PublicPair @($control, (New-TestDevice '01' 'B')) }
Expect-Rejection { Select-PublicPair @() }
$sample = Get-LinkStats @(3,6,5) 4
if ($sample.LossPct -ne 25 -or $sample.MeanAbsoluteRttChangeMs -ne 2) { throw 'Metric calculation failed.' }
if ((Get-LinkStats @() 3).LossPct -ne 100) { throw 'Total loss metric failed.' }

function Find-NetRoute($RemoteIPAddress) {
    [pscustomobject]@{InterfaceIndex = 42; IPAddress = '192.0.2.1'}
    [pscustomobject]@{InterfaceIndex = 42; DestinationPrefix = '0.0.0.0/0'}
}
Assert-TapRoute '203.0.113.1' 42 '192.0.2.1'
Expect-Rejection { Assert-TapRoute '203.0.113.1' 43 '192.0.2.1' }
Expect-Rejection { Assert-TapRoute '203.0.113.1' 42 '192.0.2.2' }
Write-Host 'Pair selection, route and metric tests passed.'

# Use synthetic devices and an in-memory registry to exercise preview, apply,
# conflict handling, partial rollback and undo without elevated privileges.
& {
    $fakeRegistry = @{}
    $fixture = @{ Devices = @($control, $data) } | ConvertTo-Json -Depth 4
    function Get-Content($LiteralPath, [switch]$Raw) { $fixture }
    function Get-PnpDevice([switch]$PresentOnly) {
        foreach ($item in @($control, $data, $aux)) { [pscustomobject]@{InstanceId=$item.Id} }
    }
    function Get-PnpDeviceProperty($InstanceId, $KeyName) {
        if ($KeyName -eq 'DEVPKEY_Device_Parent') { return @{Data=$control.Parent} }
        return @{Data='WinUSB'}
    }
    function Get-Item($LiteralPath) {
        $fake = [pscustomobject]@{ Path=$LiteralPath }
        $fake | Add-Member ScriptMethod GetValueNames {
            if ($fakeRegistry.ContainsKey($this.Path)) { 'DeviceInterfaceGUIDs' }
        }
        $fake | Add-Member ScriptMethod GetValueKind { 'MultiString' }
        $fake | Add-Member ScriptMethod GetValue { $fakeRegistry[$this.Path] }
        return $fake
    }
    function New-ItemProperty($LiteralPath, $Name, $PropertyType, $Value) {
        if ($LiteralPath -notmatch '&MI_0[01]\\FAKE\\Device Parameters$' -or
            $Name -ne 'DeviceInterfaceGUIDs' -or $PropertyType -ne 'MultiString') { throw 'Invalid write' }
        $fakeRegistry[$LiteralPath] = $Value
    }
    function Remove-ItemProperty($LiteralPath, $Name) {
        if ($Name -ne 'DeviceInterfaceGUIDs') { throw 'Invalid delete' }
        $fakeRegistry.Remove($LiteralPath)
    }
    $register = Join-Path $root 'scripts/windows/Register-WinUSB.ps1'
    & $register -Snapshot fake
    if ($fakeRegistry.Count) { throw 'Preview changed registry.' }
    & $register -Snapshot fake -Apply -Confirm:$false
    if ($fakeRegistry.Count -ne 2) { throw 'Registration failed.' }
    $key = @($fakeRegistry.Keys)[0]
    $fakeRegistry[$key] = 'foreign'
    Expect-Rejection { & $register -Snapshot fake -Undo -Apply -Confirm:$false }
    if ($fakeRegistry.Count -ne 2) { throw 'Conflict caused partial mutation.' }
    $fakeRegistry.Remove($key)
    & $register -Snapshot fake -Undo -Apply -Confirm:$false
    if ($fakeRegistry.Count) { throw 'Did not undo partial registration.' }
}
Write-Host 'Mock registration and rollback passed.'
