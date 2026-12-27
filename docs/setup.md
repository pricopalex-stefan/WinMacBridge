# Setup

Use a direct data-capable USB-C cable. The Windows PC must be the USB host and the Mac must expose the Apple `05AC:1905` peripheral. This procedure targets Windows 11 x64. There is no custom kernel driver.

## Guided setup

Use the [single Windows executable](../README.md#quick-start-for-windows-11-x64) after [enabling sharing on the Mac](#4-share-wi-fi-on-the-mac). Running it without arguments starts the bridge. Setup checks the USB hardware, then asks for administrator access and confirmation before altering drivers. Check the two device IDs in the prompt. Stop if anything is unexpected.

- The only supported pair is `05AC:1905` MI_00 and MI_01 on the same Microsoft composite parent. Setup accepts an unbound child with Code 28, the inbox UsbNcm driver with Code 10, or inbox WinUSB. It leaves the parent, private USB interfaces and existing network adapters alone.
- Setup records the USB identities and original driver choices locally, selects Microsoft WinUSB from the Windows driver store and registers the bridge on those two interfaces.
- Setup reads `dist.win10.zip` beside the program or downloads [TAP-Windows 9.27.0 from OpenVPN](https://github.com/OpenVPN/tap-windows6/releases/tag/9.27.0). It checks SHA-256 for the ZIP and x64 driver files and asks Windows to verify the catalog signature. A different existing TAP driver binary stops automatic setup. The app creates a separate adapter and saves its identity for future runs.
- When the link comes up, DHCP can change which network Windows uses. The console reports the selected IPv4 route to 1.1.1.1 without sending packets to that address. A gateway and route alone do not prove Internet access.

If setup stops partway through, keep the same Mac and USB ports. Resolve the reported error before reopening the executable or [undo guided setup](rollback.md#guided-setup). Keep Secure Boot, driver signature enforcement, Memory Integrity, antivirus and firewalls enabled.

## Manual setup

The remaining steps cover the [Preview 1 ZIP and PowerShell commands](../README.md#windows-setup-commands) or a source build. Skip the manual Windows steps if you use guided setup.

**Start with read-only checks.** Get the machine owner's approval before changing a driver, registry value, network service or sharing destination. A change to Internet Sharing can disconnect other clients. Keep Secure Boot, Memory Integrity, signature verification, antivirus and firewalls enabled throughout.

## 1. Capture the baseline

Extract the verified Windows preview or [build from source](../README.md#build-from-source). Run each Windows block from the directory containing the README. For the preview, return to that directory in each new window with `Set-Location -LiteralPath "$env:USERPROFILE\WinMacBridge"`. Review the scripts and use your normal script execution policy.

```powershell
.\scripts\windows\Diagnose.ps1
```

This saves a timestamped `before.json` and a descriptor report under `%LOCALAPPDATA%\WinMacBridge\reports`. Record the full path of the original JSON for rollback. Keep it private. Read the console for failures. The same executable can query the hub without either WinUSB child installed.

```powershell
.\build\Release\WinMacBridge.exe --inspect
```

If hub access is denied, use an authorized elevated console for inspection. Confirm a single `05AC:1905` device, the `usbccgp` parent, control **MI_00** (class 2, subclass 13) and data **MI_01** (class 10). Expect an idle data alternate with no endpoints and a second alternate with bulk IN and OUT (type 2). The control descriptor may show no interrupt IN. Never infer the pairing from two devices named “NCM Data”. A different topology or failed descriptor check is a reason to stop.

On the Mac, open Terminal in the project folder containing `scripts`. Run

```sh
./scripts/macos/diagnose.sh
./scripts/macos/sharing.sh
```

Note the active public device, any existing network service, Wi-Fi route, sharing source, checked destinations and bridge members. Take a screenshot of the current Sharing pane for rollback. A USB function can be configured while Ethernet is inactive. The Mac script reads I/O Registry data in peripheral mode. A host-side USB device list can miss this link.

## 2. Prepare the Windows pair

Once inspection succeeds, open Device Manager from an authorized administrator PowerShell window.

```powershell
Start-Process devmgmt.msc
```

Use Microsoft's [inbox WinUSB installation procedure](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb-installation#installing-winusb-by-specifying-the-system-provided-device-class) for **each** of the two public children.

1. In Device Manager use **View → Devices by connection**. Under **Properties → Details → Device instance path**, compare the entire ID to the saved report. Confirm `VID_05AC&PID_1905&MI_00` for control and `VID_05AC&PID_1905&MI_01` for data.
2. On each selected child use **Update driver → Browse my computer → Let me pick → Universal Serial Bus devices → WinUSB Device** from Microsoft. Leave the composite parent, MI_02, MI_03 and all other devices untouched.
3. If this option is unavailable, stop. A trusted, appropriately signed interface-specific INF would be required. This project ships no INF, test certificate or signing bypass.
4. Return to the administrator window. At the prompt, paste the **folder** printed after `Private rollback snapshot` by the original diagnostics run. The command appends the file name.

```powershell
$before = Join-Path (Read-Host 'Original snapshot folder') 'before.json'
.\scripts\windows\Register-WinUSB.ps1 -Snapshot $before
```

Confirm only the two expected keys appear. The following command prompts for approval and adds a WinUSB discovery GUID to those two children only. It refuses to overwrite an existing registration. Nothing is written by the preview.

```powershell
.\scripts\windows\Register-WinUSB.ps1 -Snapshot $before -Apply
```

Reconnect using the **same ports**. Check negotiation without activating the data alternate.

```powershell
.\build\Release\WinMacBridge.exe --probe
```

A successful probe prints the public pair and NTB limits. A denied registry operation is a stop condition. Do not take ownership of system keys.

## 3. Prepare one dedicated TAP adapter

Use an unused, signed OpenVPN TAP-Windows V9 adapter. An existing VPN's adapter may carry routes or be in use. With approval, obtain TAP-Windows from the [official OpenVPN community installer](https://openvpn.net/community/) and review its digital signature before installing. Select the TAP component if offered. The executable does not bundle a driver. Wintun and DCO use different APIs.

```powershell
Get-NetAdapter | Where-Object InterfaceDescription -Match 'TAP-Windows' |
    Format-Table Name, InterfaceDescription, InterfaceGuid, Status
```

Choose a dedicated disconnected adapter with DHCP enabled and MTU 1500. Save its GUID. The launcher checks the driver provider and signed status reported by Windows.

**Optional, only if you need a new adapter.** If the signed TAP-Windows driver and OpenVPN's [tapctl utility](https://community.openvpn.net/Pages/Tapctl) are already installed, you can create a dedicated adapter. Run this once in administrator PowerShell with approval. It creates a persistent device and does not install the driver.

```powershell
& "$env:ProgramFiles\OpenVPN\bin\tapctl.exe" create --hwid 'root\tap0901' --name 'WinMacBridge'
Get-NetAdapter -Name 'WinMacBridge' | Format-List Name, InterfaceDescription, InterfaceGuid, Status
```

If creation fails, check the installed components and adapter list before retrying. Continue only when the dedicated adapter appears.

## 4. Share Wi-Fi on the Mac

Run `./scripts/macos/sharing.sh --open` to identify the public USB Ethernet port and open Sharing. In [System Settings → General → Sharing → Internet Sharing](https://support.apple.com/guide/mac-help/mchlp1540/mac), record the original settings before editing. With approval, pause sharing if the controls are locked, select Wi-Fi as the source and enable the Ethernet Adapter identified by the helper. Preserve any other intended destinations. Turn sharing back on. Thunderbolt Bridge can stay selected alongside USB, but its gateway may change. Leave private `anpi` devices alone.

If the USB port has no network service and does not appear, first start the bridge below to bring its link up and check again. If needed and approved, use **Network → … → Add Service** to create a service on just that Ethernet Adapter. Name it `WinMacBridge USB` and record that it was created. Retry Internet Sharing. If macOS still hides the port, the native sharing path remains blocked. Avoid modifying PF, adding manual bridge members or assigning a guessed subnet.

Rerun `diagnose.sh`. Look for the public device as a sharing destination or a member of the sharing bridge, an IPv4 gateway on that path and Wi-Fi as the uplink. The bridge name and subnet may vary. Native sharing must supply DHCP, forwarding and NAT. A manual link-local address is insufficient for Internet access.

## 5. Start and verify

In a standard PowerShell window, enter

```powershell
$tap = [guid](Read-Host 'Dedicated TAP interface GUID')
.\scripts\windows\Start-Bridge.ps1 -TapGuid $tap -Retry
```

The bridge runs in the foreground. Connecting TAP may allow DHCP to add a default route. The project never edits route metrics or disables adapters. Once both directions increment, run in a second window

```powershell
$tap = [guid](Read-Host 'Same TAP interface GUID')
.\scripts\windows\Test-Link.ps1 -TapGuid $tap -Count 100
```

Follow the [validation checklist](validation.md) before relying on this connection. Stop with Ctrl+C or `.\scripts\windows\Stop-Bridge.ps1` in the same login session. Omit `-Retry` to exit on the first failure. See [rollback](rollback.md) for removal.
