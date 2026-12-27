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

## Preview 2 — guided Windows setup

- Confirmed that macOS Internet Sharing was enabled with Wi-Fi as source, both the public USB Ethernet port and Thunderbolt Bridge selected, and the USB port in the sharing bridge. The USB link was suspended. No Windows lease or traffic was confirmed.
- Added first-run confirmation, scoped inbox WinUSB selection, registration, a dedicated TAP-Windows adapter, a local rollback record and `--undo`. The app accepts an offline driver ZIP and reports gateway and route selection while forwarding.
- The initial Windows driver lookup returned no matching candidate. Including excluded models in single-INF enumeration and validating the Microsoft provider, model and section resolved discovery on the test runner. The app selects the verified entry in a shared list before opening each child with that list.
- [Windows and Linux checks](https://github.com/pricopalex-stefan/WinMacBridge/actions/runs/52123097461) passed. Windows confirmed inbox WinUSB discovery, valid OpenVPN archive and catalog checks, rejection of a corrupt offline ZIP, simulated forwarding and exits without hardware. The portable tests exercised device selection policy, including refusal of working UsbNcm, an unexpected INF, private interfaces and mismatched parents.
- No drivers were installed during these checks. Driver installation, rollback, access to the actual devices and end-to-end Internet service still need a Windows PC connected to the Mac.

## Preview 3 — USB queues and throughput reporting

- With Preview 2 running, the Mac's USB Ethernet port became active. The sharing bridge issued a lease, learned the peer on the cable-facing port and exchanged traffic in both directions. IPv4 forwarding counters increased. A reverse echo test did not return replies. The link reported USB High Speed (480 Mbps), which is the negotiated bus rate. The selected Windows Internet route and game latency were not independently verified.
- Preview 3 posts four USB reads, reuses receive metadata and submits up to eight TAP writes per group. It keeps two USB writes available and aggregates up to 16 ready frames within the negotiated limits. It never waits for a group to fill. The console reports traffic rates and samples RTT to the TAP gateway on the reporting thread.
- [Windows and Linux tests](https://github.com/pricopalex-stefan/WinMacBridge/actions/runs/52124923191) passed, including 332,599 protocol checks, sanitizer runs, ordered bursts, simulated unplug and shutdown with unread output pipes. Each simulated burst test delivered 2,048 frames per direction. The single-frame setting used 2,048 writes. With an OUT limit of 16, this run used 135 writes. Results vary with scheduling and traffic.
- The same Windows run measured approximately 57, 32 and 30 ns per 1,514-byte frame for the in-memory encoder and reusable decoder with groups of 1, 4 and 16. These figures exclude USB, TAP, Wi-Fi and the network. The new hardware throughput, local RTT and game ping still need a live comparison on the same pair.
