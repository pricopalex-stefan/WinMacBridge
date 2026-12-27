# Troubleshooting

| Symptom | Next check |
| --- | --- |
| Mac reports configured, suspended and Ethernet inactive | The cable enumerated. Check the Windows child drivers, then start the bridge so the active data alternate can be selected. A suspended device alone cannot confirm a cable fault. |
| Mac reports only 480 Mbps | That is the negotiated USB bus speed. Check the cable, port and device mode. The PC port's advertised speed is a ceiling. No software setting can guarantee SuperSpeed. |
| Windows Code 10 on control or Code 28 on data | Inspect the actual configuration before rebinding. A missing interrupt endpoint is one possible explanation. Capture the original INF and problem codes. |
| Hub inspector fails | Check the physical USB role, a single target, and authorized access to the hub. Cross-check with [USBView](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/usbview). Stop if the public function differs. |
| WinUSB Device absent in Device Manager | This installation path may be unavailable for that child. A production-signed package that binds just those interfaces would be needed. Avoid whole-device drivers and test certificates. |
| Missing pair after registration | Check both child services, same parent, exact GUID list and original physical ports. Reconnect once. A changed instance ID needs a fresh baseline. |
| Probe fails or the alternate was already active | Close other USB clients, stop retries and reconnect. Record the Windows error and failing request. Decimal 128 reads NTB parameters, 132 selects format, 134 sets input size, 138 sets CRC and 67 sets the filter. |
| TAP fails to open | Verify a dedicated signed TAP-Windows adapter, disconnected state, DHCP, MTU 1500 and sufficient device permissions. Release any VPN client using it. |
| Invalid NTBs increase | Stop and check NTB format, CRC, transfer boundaries and input sizes. The decoder intentionally rejects truncated or overlapping datagrams. |
| Only outbound counts rise | Check Mac Ethernet link status, public port selection and sharing destination. A Thunderbolt bridge can be present without the USB Ethernet device. |
| DHCP fails | Inspect bridge members and the actual sharing address. A hidden Ethernet service may prevent native sharing on this macOS release. See [setup](setup.md). |
| Local ping succeeds but HTTPS fails | Look separately at the selected Windows route, Mac Wi-Fi, sharing destination, DHCP resolver and NAT. A working LAN alone says nothing about Internet forwarding. |
| Another adapter wins the route | The test stops. Review `Find-NetRoute -RemoteIPAddress ADDRESS` and interface metrics. No automatic changes are made. Any temporary routing change requires separate authorization and a restore plan. |
| Reconnect loops | Stop retry mode, restore the original ports and check `--inspect` then `--probe`. Restart only after both pass. Do not reset unrelated hubs or drivers. |

[Removal and rollback](rollback.md) covers both computers.
