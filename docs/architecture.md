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

Transmit packs the longest prefix of ready TAP frames that fits the negotiated NTB OUT size and `wNtbOutMaxDatagrams`. A limit of zero leaves the application cap of 16 frames in effect. One NTH16 describes the block and an NDP16 lists its datagrams in order, followed by a null entry. The encoder accounts for growth of the table before copying the payloads and clears all gaps and padding. The negotiated divisor applies to the Ethernet payload. The pointer table uses its own alignment. Exact USB packet multiples below the limit get one padding byte in the block, outside the datagram. The startup check ensures a full 1514-byte frame fits.

Receive expects one NTB per transfer, supports multiple frames and chained NDPs, and validates all ranges before writing to TAP. It rejects truncation, nonzero trailing data, overlaps, unterminated tables, more than 16 tables or 512 frames, CRC mode and NTB32. MTU 1500 is required. There is no jumbo or tagged VLAN support. Unknown EtherTypes within the size limit are forwarded unchanged. ARP, DHCP, TCP, UDP, DNS and TLS use the two operating systems' stacks.

## Latency and recovery

Two workers service the two directions concurrently. Each request owns a separate event and OVERLAPPED structure. Both workers consume completions in submission order and block on events when idle.

- Download keeps four USB reads posted. It requests [WinUSB RAW_IO](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb-functions-for-pipe-policy-modification) on the IN endpoint only when the rounded buffer length is within the reported transfer limit. Standard WinUSB queuing remains available if the policy is unavailable. The decoder reuses its frame and range lists. Up to eight TAP writes borrow the same validated USB block. Each completes before the block is reused.
- Upload keeps 16 TAP reads available and allows two outstanding USB writes. After the first frame arrives the worker checks the ready prefix without waiting to fill a batch. It also watches for the last write to finish when traffic stops.
- The reporting thread shows rates calculated from completed Ethernet byte counts and elapsed time. It checks the local TAP gateway with a source-bound [ICMP echo request](https://learn.microsoft.com/en-us/windows/win32/api/icmpapi/nf-icmpapi-icmpsendecho2ex) when a direct route exists on that adapter. The two workers continue forwarding while the reporter waits for a response.

A stop event or worker failure signals cancellation. Each worker drains its own pending I/O before its buffer is freed. The main thread joins both workers before closing TAP and returning the USB data interface to idle. With `--retry`, a failed session closes and tries discovery again every three seconds. Guided mode retries after a running session drops. It rechecks the saved pair on reconnect. A stalled link with no completed transfers may need a manual restart. The bridge installs no persistent application service and never edits routes. DHCP and Windows route selection determine whether Internet traffic uses the adapter.
