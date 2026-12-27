# Functions shared by the Windows tools. Nothing executes when dot-sourced.
function Select-PublicPair($Devices) {
    $target = @($Devices | Where-Object { $_.Id -match '^USB\\VID_05AC&PID_1905&MI_0[01]\\[^\\]+$' })
    if ($target.Count -ne 2 -or @($target | Where-Object Id -Match '&MI_00\\').Count -ne 1 -or
        $target[0].Parent -notmatch '^USB\\VID_05AC&PID_1905\\[^\\]+$' -or
        $target[0].Parent -ne $target[1].Parent) {
        throw 'Need exactly one PID 1905 MI_00 and MI_01 on the same composite device.'
    }
    return $target
}

function Get-DedicatedTap([guid]$TapGuid) {
    $match = @(Get-NetAdapter | Where-Object { [guid]$_.InterfaceGuid -eq $TapGuid })
    if ($match.Count -ne 1 -or $match[0].InterfaceDescription -notmatch 'TAP-Windows') {
        throw 'Specify the GUID of a dedicated TAP-Windows adapter.'
    }
    $nic = $match[0]
    $driver = @(Get-CimInstance Win32_PnPSignedDriver -Filter "DeviceClass='NET'" |
        Where-Object { $_.DeviceID -eq $nic.PnPDeviceID })
    if ($driver.Count -ne 1 -or !$driver[0].IsSigned -or $driver[0].DriverProviderName -notmatch 'OpenVPN|TAP-Windows') {
        throw 'Could not verify a signed TAP-Windows driver from OpenVPN. Check Device Manager.'
    }
    return $nic
}

function Assert-TapRoute([string]$Destination, [int]$Index, [string]$Source) {
    $best = @(Find-NetRoute -RemoteIPAddress $Destination)
    if (!$best.Count -or @($best | Where-Object InterfaceIndex -NE $Index).Count -or
        !@($best | Where-Object IPAddress -EQ $Source).Count -or
        !@($best | Where-Object { $_.DestinationPrefix }).Count) {
        throw "Windows did not select TAP $Index and source $Source for $Destination. No USB result."
    }
}

function Get-LinkStats([double[]]$Samples, [int]$Sent) {
    if (!$Sent -or $Samples.Count -gt $Sent) { throw 'Invalid sample count' }
    $delta = 0.0
    for ($i = 1; $i -lt $Samples.Count; ++$i) {
        $delta += [Math]::Abs($Samples[$i] - $Samples[$i - 1])
    }
    [pscustomobject]@{
        Sent = $Sent
        Received = $Samples.Count
        LossPct = [Math]::Round(100 * ($Sent - $Samples.Count) / $Sent, 2)
        MeanMs = $(if ($Samples.Count) { [Math]::Round(($Samples | Measure-Object -Average).Average, 2) })
        MaxMs = $(if ($Samples.Count) { ($Samples | Measure-Object -Maximum).Maximum })
        MeanAbsoluteRttChangeMs = $(if ($Samples.Count -gt 1) { [Math]::Round($delta / ($Samples.Count - 1), 2) })
    }
}
