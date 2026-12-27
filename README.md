# WinMacBridge

[![Build and test](https://github.com/pricopalex-stefan/WinMacBridge/actions/workflows/build.yml/badge.svg)](https://github.com/pricopalex-stefan/WinMacBridge/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-2456a6.svg)](LICENSE)

Use a Mac's Wi-Fi connection from a Windows 11 PC over one USB-C data cable. WinMacBridge is an experimental C++20 program that forwards Ethernet frames between Apple's **05AC:1905** USB network function and a dedicated TAP-Windows adapter.

**Preview status** — A physical pair running Preview 2 established a USB link and a DHCP lease, with traffic in both directions. Preview 3 changes the forwarding loop. Its performance on hardware and end-to-end Internet access through the selected Windows route still need verification. See the [development log](docs/development-log.md) for measurements and remaining work.

```text
Windows apps ↔ TAP-Windows ↔ WinMacBridge ↔ USB-C ↔ Mac Internet Sharing ↔ Wi-Fi
```

## Quick start for Windows 11 x64

**[Download WinMacBridge.exe](https://github.com/pricopalex-stefan/WinMacBridge/releases/download/v0.1.0-preview.3/WinMacBridge.exe)** · [Release notes and checksum](https://github.com/pricopalex-stefan/WinMacBridge/releases/tag/v0.1.0-preview.3)

**Upgrading from Preview 2?** Download the new EXE while the old copy is running. Stop the old copy with **Ctrl+C** and double-click the new file. Use the same USB ports. The app reuses your setup. Keep the [previous release](https://github.com/pricopalex-stefan/WinMacBridge/releases/tag/v0.1.0-preview.2) for comparison.

**First use**

1. Connect the Mac with a USB-C data cable. On the Mac, [share Wi-Fi to the USB Ethernet port](docs/setup.md#4-share-wi-fi-on-the-mac).
2. On the PC, double-click **WinMacBridge.exe**. Review the administrator and driver prompts. Approve only if you want to bind Microsoft WinUSB to the two public USB interfaces and install a dedicated signed TAP-Windows adapter.
3. Leave the window open. Reconnect to the same ports if prompted. Press **Ctrl+C** to stop. Double-click the same file to reconnect later.

No PowerShell, Device Manager or adapter GUID is needed for guided setup. Every five seconds the window shows download and upload rates in Mbps and Windows route selection. It also checks the round trip from the PC to the local gateway when available. See [measurements](docs/validation.md#performance) to compare USB latency with game ping.

**PC offline?** Place the [official OpenVPN driver ZIP](https://github.com/OpenVPN/tap-windows6/releases/download/9.27.0/dist.win10.zip) beside the EXE as `dist.win10.zip`. Leave it zipped. Otherwise the app fetches the same package on first setup.

The preview EXE is unsigned. Keep Windows security protections enabled. Read [what changes](docs/setup.md#guided-setup) and [how to undo it](docs/rollback.md#guided-setup) before approving.

## Windows setup commands

<details>
<summary>Optional manual setup with the Preview 1 ZIP and PowerShell</summary>

Skip this section when using the guided executable.

Connect the Mac directly to the Windows 11 x64 PC with a USB-C data cable. Run **one block at a time**. Stop on any error. The first two steps leave drivers and network settings unchanged.

### 1. Download and verify the preview

Open a regular PowerShell window. This downloads [v0.1.0-preview.1](https://github.com/pricopalex-stefan/WinMacBridge/releases/tag/v0.1.0-preview.1), checks its SHA-256 and extracts it to `%USERPROFILE%\WinMacBridge`. The ZIP contains an unsigned user-mode executable, scripts and docs. It includes no drivers or certificates.

```powershell
& {
    $ErrorActionPreference = 'Stop'
    $root = Join-Path $env:USERPROFILE 'WinMacBridge'
    if (Test-Path -LiteralPath $root) { throw "Folder already exists: $root" }

    $url = 'https://github.com/pricopalex-stefan/WinMacBridge/releases/download/v0.1.0-preview.1/WinMacBridge-0.1.0-preview.1-windows-x64.zip'
    $zip = Join-Path $env:TEMP 'WinMacBridge-0.1.0-preview.1-windows-x64.zip'
    $expected = 'b7e393579eb07970704caa455445481567a730b17e50abf34b1e899c08014825'
    Invoke-WebRequest -Uri $url -OutFile $zip -UseBasicParsing
    if ((Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash -ne $expected) {
        throw 'SHA-256 mismatch. Do not use this download.'
    }
    Expand-Archive -LiteralPath $zip -DestinationPath $root
    Write-Host "Extracted to $root"
}
```

If you already extracted this verified preview to that folder, continue with step 2. For a source build, use the [setup guide](docs/setup.md) from the repository root.

### 2. Inspect the USB device and save a rollback snapshot

Use **PowerShell as Administrator** under the same Windows account for the hub inspection and registration steps. Review the [scripts](scripts/windows) first.

```powershell
Set-Location -LiteralPath "$env:USERPROFILE\WinMacBridge" -ErrorAction Stop
.\scripts\windows\Diagnose.ps1
Get-PnpDevice -PresentOnly |
    Where-Object InstanceId -Like 'USB\VID_05AC&PID_1905*' |
    Format-List Status, Class, FriendlyName, InstanceId
Get-NetAdapter |
    Format-Table Name, InterfaceDescription, InterfaceGuid, Status -AutoSize
```

Save the **Private rollback snapshot** folder printed by the script. It contains `before.json` and `usb.txt`. Keep both private. `Diagnose.ps1` runs `WinMacBridge.exe --inspect` for you.

**Check before proceeding.** Look for one `05AC:1905` composite device, `MI_00` for NCM control and `MI_01` for data with bulk IN and OUT endpoints. If inspection fails or the pair differs, [troubleshoot](docs/troubleshooting.md) before changing any driver.

### 3. Bind and register WinUSB

Open Device Manager from the administrator window.

```powershell
Start-Process devmgmt.msc
```

Follow the [driver selection instructions](docs/setup.md#2-prepare-the-windows-pair) to select **Microsoft WinUSB Device** for **MI_00 and MI_01 only**. Leave the composite parent, MI_02 and MI_03 untouched. If Windows does not offer that driver, stop. Keep driver signature enforcement and Secure Boot enabled.

After binding both children, paste the **original snapshot folder** from step 2 at the prompt. Preview the two registry keys.

```powershell
Set-Location -LiteralPath "$env:USERPROFILE\WinMacBridge" -ErrorAction Stop
$before = Join-Path (Read-Host 'Original snapshot folder') 'before.json'
.\scripts\windows\Register-WinUSB.ps1 -Snapshot $before
```

If the preview lists only the expected pair, run this in the **same window** and confirm the change.

```powershell
.\scripts\windows\Register-WinUSB.ps1 -Snapshot $before -Apply
```

Unplug and reconnect the cable to the **same ports**. Check negotiation and list the available TAP adapters.

```powershell
.\build\Release\WinMacBridge.exe --probe
Get-NetAdapter | Where-Object InterfaceDescription -Match 'TAP-Windows' |
    Format-List Name, InterfaceGuid, Status
```

The probe must print NTB16 limits. Copy the GUID of a dedicated, disconnected, signed TAP-Windows adapter with DHCP enabled and MTU 1500. If none appears, follow [TAP setup](docs/setup.md#3-prepare-one-dedicated-tap-adapter). Avoid using an adapter assigned to a VPN.

### 4. Check sharing on the Mac

On the Mac, open the repository folder in Finder, right-click the folder and choose **Services → New Terminal at Folder**. Run the following commands there. If Terminal opens in your home folder, type `cd ` with a trailing space, drag the project folder into Terminal and press Return first.

```sh
./scripts/macos/diagnose.sh
./scripts/macos/sharing.sh --open
```

In Internet Sharing, choose Wi-Fi as the source and enable the public Ethernet Adapter identified by the helper. [Mac setup](docs/setup.md#4-share-wi-fi-on-the-mac) explains how to check the destination. Port names and gateway addresses vary.

### 5. Start and test the bridge

Open a **regular PowerShell window** on Windows. Enter the dedicated TAP GUID from step 3. Leave this window running. `-Retry` reopens the bridge after a transfer failure.

```powershell
Set-Location -LiteralPath "$env:USERPROFILE\WinMacBridge" -ErrorAction Stop
$tap = [guid](Read-Host 'Dedicated TAP interface GUID')
.\scripts\windows\Start-Bridge.ps1 -TapGuid $tap -Retry
```

Once the counters increase in both directions and DHCP has assigned an address, test from a **second regular PowerShell window** using the same GUID.

```powershell
Set-Location -LiteralPath "$env:USERPROFILE\WinMacBridge" -ErrorAction Stop
$tap = [guid](Read-Host 'Same TAP interface GUID')
.\scripts\windows\Test-Link.ps1 -TapGuid $tap -Count 100
```

Look for `HTTPS via TAP verified`. The test checks the Windows route, gateway, ARP, UDP DNS, ICMP and a source-bound HTTPS request. It stops if Windows selects another adapter.

To stop, press Ctrl+C in the bridge window or run this in the second window.

```powershell
.\scripts\windows\Stop-Bridge.ps1
```

See [rollback](docs/rollback.md) to remove the registration and restore the original settings.

</details>

## Build from source

On Windows use a Visual Studio Developer PowerShell with C++ tools, a Windows SDK and CMake 3.21 or newer.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\WinMacBridge.exe --help
```

On macOS or Linux, build the portable protocol tests and microbenchmark.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/ncm_bench
```

## Documentation

| Task | Guide |
| --- | --- |
| Identify devices and prepare both computers | [Setup](docs/setup.md) |
| Measure loss, RTT variation and throughput | [Validation](docs/validation.md) |
| Diagnose an inactive link or missing DHCP lease | [Troubleshooting](docs/troubleshooting.md) |
| Remove registration and restore original settings | [Rollback](docs/rollback.md) |
| Understand the protocol and supported hardware | [Architecture](docs/architecture.md) · [Research](docs/research.md) |

## License

[MIT](LICENSE). Third-party software retains its own license.
