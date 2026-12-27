[CmdletBinding()]
param(
    [Parameter(Mandatory)][guid]$TapGuid,
    [ValidateRange(1,1000)][int]$Count = 20,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9.-]{0,251}[a-zA-Z0-9]$')][string]$Site = 'example.com',
    [ipaddress]$IperfServer
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\Common.ps1"
$nic = Get-DedicatedTap $TapGuid
$index = $nic.ifIndex
$lease = @(Get-NetIPAddress -InterfaceIndex $index -AddressFamily IPv4 -AddressState Preferred |
    Where-Object { $_.PrefixOrigin -eq 'Dhcp' -and $_.IPAddress -notlike '169.254.*' })
if ($lease.Count -ne 1) { throw 'Expected one TAP DHCP address. Inspect USB counters and Mac sharing.' }
$source = $lease[0].IPAddress
$gateway = @(Get-NetRoute -InterfaceIndex $index -DestinationPrefix '0.0.0.0/0' |
    Sort-Object RouteMetric | Select-Object -ExpandProperty NextHop -First 1)
if (!$gateway.Count -or $gateway[0] -eq '0.0.0.0') { throw 'No DHCP gateway on TAP.' }
$gw = $gateway[0]
$dns = (Get-DnsClientServerAddress -InterfaceIndex $index -AddressFamily IPv4).ServerAddresses |
    Select-Object -First 1
if (!$dns) { throw 'No TAP IPv4 DNS server.' }
Write-Host "TAP #$index IPv4=$source gateway=$gw DNS=$dns"
$start = Get-NetAdapterStatistics -Name $nic.Name

function Measure-Peer([string]$Address, [int]$Total) {
    Assert-TapRoute $Address $index $source
    $ping = [Net.NetworkInformation.Ping]::new()
    try {
        $times = @(for ($n = 0; $n -lt $Total; ++$n) {
            $result = $ping.Send($Address, 1000)
            if ($result.Status -eq 'Success') { $result.RoundtripTime }
            Start-Sleep -Milliseconds 200
        })
    } finally { $ping.Dispose() }
    Assert-TapRoute $Address $index $source
    Write-Host "ICMP to $Address"
    Get-LinkStats $times $Total | Format-List
}

Measure-Peer $gw ([Math]::Min(5, $Count))
$arp = Get-NetNeighbor -InterfaceIndex $index -IPAddress $gw
if (!$arp.LinkLayerAddress -or $arp.State -in 'Incomplete','Unreachable') { throw 'Gateway ARP failed.' }
Write-Host "Gateway neighbor state $($arp.State)"

# Issue a real UDP query on a socket bound both to the lease and interface.
# Normal resolver cache hits cannot satisfy this check.
Assert-TapRoute $dns $index $source
$client = [Net.Sockets.UdpClient]::new([Net.IPEndPoint]::new([ipaddress]$source, 0))
try {
    $client.Client.ReceiveTimeout = 4000
    $client.Client.SetSocketOption([Net.Sockets.SocketOptionLevel]::IP,
        [Net.Sockets.SocketOptionName]31, [Net.IPAddress]::HostToNetworkOrder([int]$index))
    $client.Connect([ipaddress]$dns, 53)
    [byte[]]$query = @((Get-Random -Maximum 256), (Get-Random -Maximum 256), 1,0,0,1,0,0,0,0,0,0)
    foreach ($label in $Site.Split('.')) {
        if (!$label.Length -or $label.Length -gt 63) { throw 'Invalid DNS label' }
        $query += [byte]$label.Length
        $query += [Text.Encoding]::ASCII.GetBytes($label)
    }
    $query += [byte[]](0,0,1,0,1)
    [void]$client.Send($query, $query.Length)
    $peer = [Net.IPEndPoint]::new([ipaddress]::Any, 0)
    $reply = $client.Receive([ref]$peer)
    if ($reply.Length -lt 12 -or $reply[0] -ne $query[0] -or $reply[1] -ne $query[1] -or
        ($reply[2] -band 130) -ne 128 -or ($reply[3] -band 15) -or !($reply[6] + $reply[7])) {
        throw 'UDP DNS response invalid, empty, or truncated.'
    }
} finally { $client.Dispose() }
Write-Host 'Received a UDP DNS answer on TAP.'
$remote = Resolve-DnsName -Name $Site -Server $dns -Type A -DnsOnly -NoHostsFile |
    Where-Object Type -EQ A | Select-Object -First 1 -ExpandProperty IPAddress
if (!$remote) { throw 'No A record from the TAP resolver.' }
Assert-TapRoute $dns $index $source
Assert-TapRoute $remote $index $source
$path = Find-NetRoute -RemoteIPAddress $remote | Where-Object { $_.DestinationPrefix }
if ($path.NextHop -ne $gw) { throw 'Site route does not use the TAP gateway.' }
Measure-Peer $remote $Count
$mapping = '{0}:443:{1}' -f $Site, $remote
$report = & curl.exe -q -4 --noproxy '*' --resolve $mapping --interface $source --fail --silent --show-error --max-time 15 --output NUL --write-out '%{local_ip} %{remote_ip} %{http_code} %{time_total}' "https://$Site/"
if ($LASTEXITCODE -ne 0) { throw 'HTTPS request failed.' }
$values = $report -split ' '
if ($values[0] -ne $source -or $values[1] -ne $remote -or $values[2] -notmatch '^2\d\d$') {
    throw "Unexpected HTTPS path or response: $report"
}
Assert-TapRoute $remote $index $source
$end = Get-NetAdapterStatistics -Name $nic.Name
if ($end.ReceivedBytes -le $start.ReceivedBytes -or $end.SentBytes -le $start.SentBytes) {
    throw 'No matching bidirectional TAP traffic. Inconclusive.'
}
Write-Host "HTTPS via TAP verified for $Site (source, peer, status, seconds): $report"
if ($IperfServer) {
    $server = $IperfServer.IPAddressToString
    Assert-TapRoute $server $index $source
    & iperf3.exe -4 -B $source -c $server -t 10
    if ($LASTEXITCODE) { throw 'TCP iperf3 failed.' }
    & iperf3.exe -4 -B $source -c $server -u -b 5M -t 10
    if ($LASTEXITCODE) { throw 'UDP iperf3 failed.' }
    Assert-TapRoute $server $index $source
}
