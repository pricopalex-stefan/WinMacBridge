# How the bridge works

```text
Windows applications
     ↕  Windows TCP/IP, DHCP client and resolver
TAP-Windows V9                  Ethernet II, MTU 1500
     ↕  overlapped ReadFile / WriteFile
WinMacBridge                    NTB16 ↔ Ethernet frames
     ↕  WinUSB bulk OUT / IN    paired public children only
Mac USB device mode             AppleUSBNCMControl + AppleUSBNCMData
     ↕  public Ethernet port
macOS Internet Sharing         DHCP, forwarding, NAT
     ↕  Wi-Fi
Internet
```

## Guided Windows setup

Launching the program without arguments runs `--connect`. First use starts an elevated setup process after identifying the public pair. It checks hub descriptors and the Microsoft WinUSB model, then asks for confirmation. Setup records the original choices and uses SetupAPI to select the inbox WinUSB driver on the two individual children. The TAP package comes from the official OpenVPN release or the same ZIP supplied locally. The installer checks pinned hashes and catalog trust before staging the driver. It records the new TAP adapter's device instance and network GUID. Later launches check these identities before forwarding. See [setup](setup.md#guided-setup) and [rollback](rollback.md#guided-setup).

## USB selection

The hub inspector queries each hub's connection metadata. Only `05AC:1905` gets configuration descriptor requests. The [Windows hub IOCTL](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/usbioctl/ni-usbioctl-ioctl_usb_get_descriptor_from_node_connection) works independently of the function driver. It reads a configuration header first, then the declared length. It reports interface classes, alternates, pipe addresses and maximum packet sizes. Descriptor index zero is supported on single-configuration targets.

After registration, SetupAPI locates one MI_00 and one MI_01 with a common parent under the project GUID. Each child has its own file handle. The bridge checks WinUSB interface identity and the configuration, falling back to the hub for a partial child view. It checks the CDC union when present, validates the idle and active data alternates and cross-checks both bulk pipes after activation. It never opens MI_02 or MI_03. Multiple candidates, conflicting unions and ambiguous endpoint layouts fail closed. No link notification endpoint is required.

## Session and framing

The probe reads `GET_NTB_PARAMETERS` on interface 0. Start requires the idle data alternate. It requests NTB16 if both formats are offered, disables CRC when selectable and reduces oversized receive blocks to the 16-bit limit. It asks for directed, multicast and broadcast traffic if the NCM capability advertises a packet filter. Failed required transfers end the session.

Transmit builds one NTH16 and one NDP16 with a null terminator per frame. The negotiated divisor applies to the Ethernet payload. The pointer table uses its own alignment. Exact USB packet multiples below the limit get one padding byte in the block, outside the datagram. The startup check ensures a full 1514-byte frame fits.

Receive expects one NTB per transfer, supports multiple frames and chained NDPs, and validates all ranges before writing to TAP. It rejects truncation, nonzero trailing data, overlaps, unterminated tables, more than 16 tables or 512 frames, CRC mode and NTB32. MTU 1500 is required. There is no jumbo or tagged VLAN support. Unknown EtherTypes within the size limit are forwarded unchanged. ARP, DHCP, TCP, UDP, DNS and TLS use the two operating systems' stacks.

## Latency and recovery

Two workers service the two directions concurrently. Each uses one outstanding overlapped operation at a time, with blocking event waits, bounded writes and no batching timer. This bounds queueing in the process. It may limit peak throughput. The Windows scheduler, USB controller, Wi-Fi, router, NAT and remote server all affect gaming latency. No gaming performance target has been measured.

A stop event or worker failure signals cancellation. Each worker drains its own pending I/O before its buffer is freed. The main thread joins both workers before closing TAP and returning the USB data interface to idle. With `--retry`, a failed session closes and tries discovery again every three seconds. Guided mode retries after a running session drops. It rechecks the saved pair on reconnect. A stalled link with no completed transfers may need a manual restart. The bridge installs no persistent application service and never edits routes. DHCP and Windows route selection determine whether Internet traffic uses the adapter.
