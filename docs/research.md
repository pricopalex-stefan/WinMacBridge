# Design evidence

The target is a Mac in USB device mode and a conventional Windows USB host. USB-C does not imply Thunderbolt networking, a particular link speed or an active Ethernet link. The chosen design keeps the Windows composite parent and private Apple function in place.

## Source review

| Source and reviewed revision | Relevant evidence and limit |
| --- | --- |
| [HexBen123, a3d6f33](https://github.com/HexBen123/apple-ncm-tap-windows/tree/a3d6f3334aa7a772201177d00ebc127cd29f8f63) | The WinUSB session, codec, TAP adapter and loop demonstrate split 00/01 access for PID 1902. The reported peer IP traffic supports the architecture. There was no repository license granting reuse at this revision. No code was copied. |
| [abyssband, 14821c0](https://github.com/abyssband/apple-usbc-link/tree/14821c01214f9c055e0166252a70e1c86ad46b25) | MIT. The PID 1905 probe activates data alternates and reads NTB16 over two endpoint pairs. Its INF claims the parent and the probe uses fixed pipes. This project needs just the public function and discovers its endpoints at runtime. |
| [shrekoverflow, 36137d3](https://github.com/shrekoverflow/apple-ncm/tree/36137d3a9c3c9866000488722e489c3a6c977243) | Linux source matches 1905 and relaxes the interrupt requirement. Linux changes are GPL-2.0. The included Windows sample has its own MIT license. |
| [by1907047, 4174afb](https://github.com/by1907047/apple-usb-ncm/tree/4174afb7103f236d7ffaa069f59f4568c32e074e) | MIT with separate third-party notices. Kernel implementation checks for the 1902 parent. Its [reconnect reports](https://github.com/by1907047/apple-usb-ncm/pull/2) motivated explicit unplug and restart checks. Test-signed deployment is outside this project's requirements. |
| [leewensong, f230a7e](https://github.com/leewensong/apple-ncm/tree/f230a7eb530bfb52cebed360aee9891379aeacad) | The 1905 branch in the host device code permits a missing interrupt pipe. Microsoft-derived Windows code and Linux patches have separate licensing. Published Windows builds are test prototypes. |
| [Microsoft, 48d9321](https://github.com/microsoft/NCM-Driver-for-Windows/tree/48d93213022dce92d518adc60c91fbbb0beab498) | MIT. The sample host requires an interrupt pipe during preparation. Its common NTB code and class-request definitions informed the wire-format checks. It is a reference implementation. A Windows Code 10 by itself cannot identify the cause. |
| [klesun, 405acca](https://gist.github.com/klesun/5d61fed2b20600cd5f9aae4e34252220/405acca09530e8d16277a15ac04697e2e7091964) | A reported 1905 LAN path through patched Linux in a VM. It adds USB capture, another routing boundary and recovery dependencies. No explicit reuse license was assumed. |
| [jhcandelario, f09611e](https://github.com/jhcandelario/usb-ncm-connect-mac-windows/tree/f09611eb1c812c2c0e80535673c46ab22b5e3480) | MIT. Additional evidence for the 1902 control endpoint quirk. A source patch for a kernel driver requires an appropriate signed deployment. |

The fork and issue search also found a [Linux 1905 quirk proposal](https://gist.github.com/AlexCheema/0b1c492687dd0d382fcd412be92c4fc2), a [different PID on another Mac](https://github.com/shrekoverflow/apple-ncm/issues/1), and upstream discussions of [NTB table sizing](https://github.com/microsoft/NCM-Driver-for-Windows/issues/27) and [persistent TX stalls](https://github.com/microsoft/NCM-Driver-for-Windows/issues/29). These reports support explicit length checks and full-session recovery. They do not prove the target's descriptor layout or performance.

## Selection

The 1902 report demonstrates a working split binding, while the 1905 probe demonstrates bulk transfers using a whole-device binding. Combining these findings into a split 1905 session is an experiment. A real Windows hub dump and negotiation are still required. The implementation uses original C++ and PowerShell, Microsoft's [WinUSB APIs](https://learn.microsoft.com/en-us/windows/win32/api/winusb/nf-winusb-winusb_controltransfer) and the existing [TAP-Windows device API](https://github.com/OpenVPN/tap-windows6/blob/master/src/tap-windows.h). No third-party drivers or scripts are redistributed.

Using TAP gives the Windows network stack complete Ethernet frames, including broadcasts. A raw file receiver cannot provide system-wide routing. A custom kernel driver would require a production signing and deployment process. Manual inbox WinUSB binding is conditional on Windows offering that choice for both individual children.
