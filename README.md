# WinMacBridge

[![Build and test](https://github.com/pricopalex-stefan/WinMacBridge/actions/workflows/build.yml/badge.svg)](https://github.com/pricopalex-stefan/WinMacBridge/actions/workflows/build.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-2456a6.svg)](LICENSE)

Use a Mac's Wi-Fi connection from a Windows 11 PC over one USB-C data cable. WinMacBridge is an experimental C++20 program that forwards Ethernet frames between Apple's **05AC:1905** USB network function and a dedicated TAP-Windows adapter.

**Preview status** — The Windows executable builds and the forwarding loop passes simulated I/O tests. A physical Mac confirmed USB configuration. Internet access through a real Windows–Mac pair is still unverified. See the [development log](docs/development-log.md) for measurements and remaining work.

```text
Windows apps ↔ TAP-Windows ↔ WinMacBridge ↔ USB-C ↔ Mac Internet Sharing ↔ Wi-Fi
```

## Start with diagnostics

1. Download the [Windows x64 preview](https://github.com/pricopalex-stefan/WinMacBridge/releases) or build from source. Verify the archive checksum before extracting it. The preview is an unsigned user-mode executable with scripts. It contains no drivers or certificates.
2. Connect the cable. In PowerShell from the extracted directory, run `.\scripts\windows\Diagnose.ps1`. The script saves a private snapshot and inspects the USB configuration through the hub.
3. On the Mac, run `./scripts/macos/diagnose.sh` and `./scripts/macos/sharing.sh`. The scripts distinguish the public USB Ethernet port from private Apple interfaces.
4. Follow the [setup guide](docs/setup.md) before changing any bindings or sharing settings. The bridge needs **Microsoft WinUSB on MI_00 and MI_01**, a dedicated signed TAP-Windows adapter using DHCP and MTU 1500, and Internet Sharing from Wi-Fi to the public USB Ethernet port.

Keep the composite parent, private interfaces, other network adapters and security features intact. WinUSB installation depends on the choices Windows offers for the two children. macOS must expose a compatible sharing destination.

## Run after setup

```powershell
$tap = [guid](Read-Host 'Dedicated TAP interface GUID')
.\scripts\windows\Start-Bridge.ps1 -TapGuid $tap
```

Stop with Ctrl+C or `.\scripts\windows\Stop-Bridge.ps1`. Use `-Retry` on the start command to reopen after a transfer failure. Test from another PowerShell window using the same GUID.

```powershell
$tap = [guid](Read-Host 'Dedicated TAP interface GUID')
.\scripts\windows\Test-Link.ps1 -TapGuid $tap
```

The test checks the selected route, ARP, gateway, UDP DNS, ICMP and a source-bound HTTPS request. It stops if Windows selects another adapter. Gaming latency and throughput depend on the complete path.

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
