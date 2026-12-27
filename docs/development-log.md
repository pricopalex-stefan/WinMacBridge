# Development log

## 2026-12-27 · Initial preview

### Observed on a physical Mac

- Apple silicon MacBook Air, M5, macOS 27.2.1. The default IPv4 route used the active Wi-Fi interface.
- The USB host device list did not show the PC. Inspecting the **device controller** instead confirmed Apple 05AC:1905, configuration 1, high speed (480 Mbps), with the link suspended at the time of inspection.
- Two controller instances each exposed a public control/data pair and an auxiliary pair. Only one public function was configured. Its Ethernet media was inactive. Matching the I/O Registry's public function to its BSD child identified the cable-facing port.
- The machine's existing Internet Sharing destination was the Thunderbolt bridge. The configured USB interface was absent from its member list and had no listed network service. IPv4 forwarding was enabled. This combination does not establish NAT to the PC.
- Inspection was read-only. No sharing, security, driver or network settings were changed. No private device instance strings or network snapshots are included here.

### Decisions and setbacks

- Reviewed the [reference implementations and licenses](research.md). Chose WinUSB on the public pair and TAP for Ethernet. The 1902 precedent and the 1905 parent-binding example answer different parts of the problem. The combined approach needs physical validation.
- Kept a separate hub inspection path because a WinUSB-only probe cannot diagnose a failing inbox driver before rebinding. Treated the missing interrupt endpoint as a hypothesis until a Windows capture confirms it.
- Fixed a Windows SDK header ordering conflict in the LLVM-MinGW cross-build. The first MSVC run built the bridge but rejected an indirect standard library include in the tests. Added the missing header. Windows PowerShell 5.1 then exposed a metrics parsing incompatibility that PowerShell 7 had accepted. Both versions now run in CI.

### Built and tested

- Compiled the portable code with Apple Clang and the x64 Windows program with LLVM-MinGW. Ran the native codec tests in Release and under AddressSanitizer and UndefinedBehaviorSanitizer. Tests include 10,000 seeded round trips with mutations, alternate discovery, NTB boundaries, overlapping ranges and cyclic NDP rejection.
- [Windows and Linux CI run](https://github.com/pricopalex-stefan/WinMacBridge/actions/runs/52119273034) passed. Windows MSVC built the executable. The CLI, PowerShell checks, Windows snapshot collection and missing-device exits ran on a hosted Windows runner. Linux ran the portable tests with sanitizers.
- The Windows message-pipe fixture drove both forwarding workers across two sessions, each with 128 frames per direction, malformed USB input, an oversized TAP frame, and either a simulated disconnect or a clean stop. It exercised overlapped completion and cancellation without a USB device or TAP driver. Registry writes and rollback were exercised against a mock registry.
- The Windows codec microbenchmark in that run measured approximately 122, 130 and 134 ns per in-memory encode/decode for 64, 256 and 1514 bytes respectively. These samples exclude USB transfers and networking.

### Still open

The target Windows computer was outside the available shell. The reported inbox driver failures and device IDs are starting evidence. Full descriptors, inbox WinUSB availability for both children, class requests, real RX/TX, TAP media, DHCP, ARP, bidirectional ping, NAT, DNS, HTTPS, TCP/UDP performance, game traffic, jitter and cable recovery remain unverified. Follow the [hardware checklist](validation.md).
