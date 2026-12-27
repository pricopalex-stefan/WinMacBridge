# Validation checklist

Use this sequence on the target PC and Mac. Keep the two consoles visible. A passing test is specific to its stage.

| Stage | Evidence to collect |
| --- | --- |
| USB enumeration | `Diagnose.ps1` reports the expected VID, PID, composite parent, separate 00 and 01 children and verified bulk endpoints. Compare the Mac's configured function and link speed. |
| Control path | `--probe` prints NTB16 parameters. Record negotiated limits. |
| USB and TAP | Start the bridge. Check TAP link status and the five-second counters. USB IN blocks must increase, valid frames must reach TAP and TAP frames must complete bulk OUT. Rejected blocks or dropped frames should stay at zero. |
| DHCP | Windows obtains a preferred IPv4 address, gateway and resolver on the dedicated TAP. A self-assigned 169.254 address fails this check. |
| ARP and gateway | `Test-Link.ps1` checks the TAP neighbor entry and measures gateway ICMP. Confirm the gateway matches the actual sharing address on the Mac. |
| Reverse traffic | From the Mac run `./scripts/macos/check-peer.sh WINDOWS_TAP_IPV4` with the assigned address. It checks the route before sending interface-bound pings. A firewall may block echo. Do not disable it. |
| Internet path | Run the command below. Require a matching TAP source, route via the Mac, UDP DNS answer, HTTPS certificate validation and a 2xx response with increasing TAP byte counters. |
| Performance | Compare idle and loaded RTT, loss, jitter and throughput. Use a server you control for iperf3. |
| Recovery | Stop, restart with `-Retry`, unplug for ten seconds, reconnect on the same ports, wait for a new session and DHCP, then repeat all network checks. Record time to first verified HTTPS response. Repeat after sleep and wake. |

```powershell
$tap = [guid](Read-Host 'Dedicated TAP interface GUID')
.\scripts\windows\Test-Link.ps1 -TapGuid $tap -Count 100
```

The default destination is `example.com`. Use `-Site` with another public HTTPS DNS name serving a 2xx response if needed. The script checks Windows' chosen IPv4 route using [Find-NetRoute](https://learn.microsoft.com/en-us/powershell/module/nettcpip/find-netroute). It sends a UDP/53 query bound to the TAP lease and [outbound interface](https://learn.microsoft.com/en-us/windows/win32/winsock/ipproto-ip-socket-options), resolves the site using the TAP DNS server, and pins curl to that resolved address and local source with proxies disabled. It checks the route before and after the probes. ICMP results are route-checked and reported separately. A remote host can reject ping and still serve HTTPS.

On the Mac, verify Wi-Fi is still the actual uplink. For stronger confirmation, observe only headers for the reported remote IPv4 address on both the USB sharing side and Wi-Fi with an authorized capture. Expect the source to change from the Windows lease on the inside to the Mac's uplink address outside. Redact network details before sharing reports. These checks cover one IPv4 path. VPN policy, per-app routing and IPv6 can differ. Confirm a game's live server route separately.

## Performance

For a quick comparison leave the PC on the same USB ports, Wi-Fi network and game server. Use the same transfer in both directions for each version, one version at a time. Compare an idle minute with a minute under load. Keep the old EXE until the new version is working.

- **Download** and **Upload** count Ethernet bytes completed by the bridge in the last reporting interval. The rates include local traffic and protocol headers. They depend on the load you provide.
- **PC to gateway RTT** measures the local round trip through TAP and USB to the Mac when it is the gateway. A small or stable value here alongside a high game ping calls for separate checks of the Wi-Fi and remote path. An unanswered echo alone cannot diagnose a forwarding failure.
- **OUT blocks** counts completed USB writes. Compare changes in frames to USB and OUT blocks over the same interval. More frames than blocks indicate aggregation. Small isolated packets can still use one block each.

For a LAN benchmark, start `iperf3 -s -1` on the Mac bound with `-B` to the actual sharing address, or use an existing authorized iperf3 host. The helper performs two tests, so use a server that accepts two runs or restart the one-shot server between them. To run both unattended, start `iperf3 -s -B ADDRESS` and stop it afterward. Keep firewall rules intact. From Windows run

```powershell
$server = [ipaddress](Read-Host 'Authorized iperf3 server IPv4 address')
.\scripts\windows\Test-Link.ps1 -TapGuid $tap -Count 100 -IperfServer $server
```

The optional test sends TCP for ten seconds and UDP at 5 Mbit/s for ten seconds. Repeat with a second console measuring latency during the load. A server on the Mac measures the local hop. A remote server measures the longer path through NAT. RTT variation here is the mean absolute difference between successive successful ping samples. iperf3's UDP jitter is a separate measurement. Repeat runs before drawing conclusions about gaming.

For codec costs alone, run `build/Release/ncm_bench.exe` after a source build or `./build/ncm_bench` on Unix. This measures an encode/decode loop in memory, excluding USB, TAP, NAT and radio time.
