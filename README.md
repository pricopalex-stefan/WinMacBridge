# WinMacBridge

An experimental C++20 Ethernet bridge for connecting a Windows 11 PC to a Mac over USB-C. It targets the Apple `05AC:1905` public CDC-NCM function, using Microsoft WinUSB and an existing TAP-Windows adapter. macOS Internet Sharing provides DHCP, routing and NAT.

**Hardware validation pending.** USB enumeration alone does not establish an Ethernet link or Internet access. No driver, certificate or network settings are installed by the executable.

## Build and inspect

In a Visual Studio Developer PowerShell with C++ tools, a Windows SDK and CMake installed, run

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\scripts\windows\Diagnose.ps1
```

On the Mac run `./scripts/macos/diagnose.sh`. Keep diagnostic output private.

## License

[MIT](LICENSE). No third-party drivers are bundled.
