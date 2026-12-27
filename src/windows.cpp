#include "operation.hpp"
#include "easy.hpp"

#include <cfgmgr32.h>
#include <setupapi.h>
#include <usbioctl.h>
#include <algorithm>
#include <cstddef>
#include <iostream>
#include <memory>
#include <regex>

using namespace ncm;

namespace {
constexpr GUID hubs{0xf18a0e88,0xc30c,0x11d0,{0x88,0x15,0x00,0xa0,0xc9,0x06,0xbe,0xd8}};
constexpr GUID public_ncm{0x1867a0d2,0xf9b0,0x490a,{0xb8,0x38,0xa5,0x25,0x9c,0x03,0xc7,0x3e}};

struct Device {
    std::wstring path, id;
    DEVINST instance;
};

std::vector<Device> devices(const GUID& guid) {
    std::vector<Device> list;
    std::unique_ptr<void, decltype(&SetupDiDestroyDeviceInfoList)> set(
        SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE),
        SetupDiDestroyDeviceInfoList);
    require(set.get() != INVALID_HANDLE_VALUE, "SetupDiGetClassDevs");
    for (DWORD i = 0;; ++i) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(set.get(), nullptr, &guid, i, &iface)) {
            if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
            require(FALSE, "SetupDiEnumDeviceInterfaces");
        }
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(set.get(), &iface, nullptr, 0, &size, nullptr);
        if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) require(FALSE, "USB path size");
        Buffer storage(size);
        auto detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
        detail->cbSize = sizeof(*detail);
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        require(SetupDiGetDeviceInterfaceDetailW(set.get(), &iface, detail, size, nullptr, &info),
                "SetupDiGetDeviceInterfaceDetail");
        wchar_t id[MAX_DEVICE_ID_LEN]{};
        require(SetupDiGetDeviceInstanceIdW(set.get(), &info, id, MAX_DEVICE_ID_LEN, nullptr),
                "SetupDiGetDeviceInstanceId");
        list.push_back({detail->DevicePath, id, info.DevInst});
    }
    return list;
}

std::pair<std::wstring, std::wstring> pair_paths() {
    std::wstring paths[2];
    DEVINST parent{};
    for (const auto& dev : devices(public_ncm)) {
        const std::wstring prefix = L"USB\\VID_05AC&PID_1905&MI_0";
        if (_wcsnicmp(dev.id.c_str(), prefix.c_str(), prefix.size()) ||
            dev.id.size() < prefix.size() + 2 || dev.id[prefix.size()+1] != L'\\') continue;
        int n = dev.id[prefix.size()] - L'0';
        if (n != 0 && n != 1) continue;
        DEVINST current{};
        if (!paths[n].empty() || CM_Get_Parent(&current, dev.instance, 0) != CR_SUCCESS ||
            (parent && current != parent))
            throw std::runtime_error("Need exactly one public pair with a common composite parent");
        parent = current;
        paths[n] = dev.path;
    }
    if (paths[0].empty() || paths[1].empty())
        throw std::runtime_error("Missing PID 1905 WinUSB MI_00/01. Check registration and reconnect.");
    return {paths[0], paths[1]};
}

Buffer config_from_port(HANDLE hub, ULONG port) {
    auto read = [&](USHORT size) {
        constexpr DWORD header = offsetof(USB_DESCRIPTOR_REQUEST, Data);
        Buffer data(header + size);
        auto req = reinterpret_cast<USB_DESCRIPTOR_REQUEST*>(data.data());
        req->ConnectionIndex = port;
        req->SetupPacket.bmRequest = 0x80;
        req->SetupPacket.bRequest = 6;
        req->SetupPacket.wValue = 2 << 8;
        req->SetupPacket.wLength = size;
        DWORD count = 0;
        require(DeviceIoControl(hub, IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION,
                                req, DWORD(data.size()), req, DWORD(data.size()), &count, nullptr),
                "Read hub configuration descriptor");
        if (count != data.size()) throw std::runtime_error("Incomplete hub descriptor");
        return Buffer(data.begin() + header, data.end());
    };
    auto header = read(9);
    return read(USHORT(header[2] + 256 * header[3]));
}

// Works before WinUSB is bound. Query only the target's configuration and
// leave every hub port, configuration and alternate setting untouched.
Buffer find_config(bool verbose) {
    Buffer found;
    for (const auto& d : devices(hubs)) {
        HANDLE raw = CreateFileW(d.path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, 0, nullptr);
        if (raw == INVALID_HANDLE_VALUE) continue;
        Handle hub(raw);
        USB_NODE_INFORMATION node{};
        DWORD bytes = 0;
        if (!DeviceIoControl(hub, IOCTL_USB_GET_NODE_INFORMATION, &node, sizeof(node),
                             &node, sizeof(node), &bytes, nullptr)) continue;
        for (ULONG port = 1; port <= node.u.HubInformation.HubDescriptor.bNumberOfPorts; ++port) {
            Buffer info(sizeof(USB_NODE_CONNECTION_INFORMATION_EX) + 32 * sizeof(USB_PIPE_INFO));
            auto c = reinterpret_cast<USB_NODE_CONNECTION_INFORMATION_EX*>(info.data());
            c->ConnectionIndex = port;
            if (!DeviceIoControl(hub, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX,
                                 c, DWORD(info.size()), c, DWORD(info.size()), &bytes, nullptr) ||
                c->ConnectionStatus != DeviceConnected || c->DeviceDescriptor.idVendor != 0x05ac ||
                c->DeviceDescriptor.idProduct != 0x1905) continue;
            if (!found.empty()) throw std::runtime_error("Multiple Macs connected. Isolate one target.");
            if (verbose) std::cout << "05AC:1905 port " << port << ", current configuration "
                << +c->CurrentConfigurationValue << ", USB speed enum " << +c->Speed
                << ", configurations " << +c->DeviceDescriptor.bNumConfigurations << '\n';
            if (c->DeviceDescriptor.bNumConfigurations != 1)
                throw std::runtime_error("Multiple configurations unsupported");
            found = config_from_port(hub, port);
            if (found.size() < 9 || (c->CurrentConfigurationValue && found[5] != c->CurrentConfigurationValue))
                throw std::runtime_error("Configuration mismatch");
        }
    }
    if (found.empty()) throw std::runtime_error("No accessible 05AC:1905 hub port. Check cable or hub permissions.");
    return found;
}

void request(UsbInterface& device, Byte code, USHORT value = 0, Byte* data = nullptr,
             USHORT length = 0, bool input = false) {
    WINUSB_SETUP_PACKET setup{Byte(input ? 0xa1 : 0x21), code, value, 0, length};
    ULONG transferred = 0;
    if (!WinUsb_ControlTransfer(device.usb, setup, data, length, &transferred, nullptr)) {
        const auto error = GetLastError();
        throw std::system_error(int(error), std::system_category(), "NCM request " + std::to_string(code));
    }
    if (transferred != length) throw std::runtime_error("Short NCM control transfer");
}
} // namespace

UsbInterface::UsbInterface(const std::wstring& path)
    : file(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr)) {
    require(WinUsb_Initialize(file, &usb), "WinUsb_Initialize");
}

Session::Session(const std::wstring& ctl, const std::wstring& bulk) : control(ctl), data(bulk) {
    USB_INTERFACE_DESCRIPTOR a{}, b{};
    require(WinUsb_QueryInterfaceSettings(control.usb, 0, &a), "Control interface");
    require(WinUsb_QueryInterfaceSettings(data.usb, 0, &b), "Data interface");
    if (a.bInterfaceNumber != 0 || a.bInterfaceClass != 2 || a.bInterfaceSubClass != 13 ||
        b.bInterfaceNumber != 1 || b.bInterfaceClass != 10)
        throw std::runtime_error("Unexpected WinUSB control/data pairing");

    // usbccgp may expose only the descriptors of the individual child.
    Buffer config(65535);
    ULONG count = 0;
    if (!WinUsb_GetDescriptor(control.usb, 2, 0, 0, config.data(), ULONG(config.size()), &count) ||
        count < 9 || config[4] < 2) {
        config = find_config(false);
    } else config.resize(count);
    link = inspect(config, &std::cout);

    Byte idle{};
    require(WinUsb_GetCurrentAlternateSetting(data.usb, &idle), "Read data alternate");
    if (idle) throw std::runtime_error("Data already active. Close other USB clients and reconnect.");
    Buffer p(28);
    request(control, 0x80, 0, p.data(), USHORT(p.size()), true);
    limits = negotiate(p);
    Buffer check;
    encode(check, Buffer(max_frame), limits, link.out_packet, 0);
    std::cout << "NTB16 IN " << limits.rx << ", OUT " << limits.tx << ", divisor "
              << limits.divisor << ", remainder " << limits.remainder
              << ", alignment " << limits.alignment << ", OUT frames per block up to "
              << (limits.out_datagrams ? std::min(max_batch, limits.out_datagrams) : max_batch) << '\n';
}

void Session::activate() {
    if (limits.dual_format) request(control, 0x84); // SET_NTB_FORMAT(16)
    if (link.capabilities & 0x10) request(control, 0x8a); // no CRC
    if (limits.resize_rx) {
        Byte size[]{Byte(limits.rx), Byte(limits.rx >> 8), 0, 0};
        request(control, 0x86, 0, size, sizeof(size));
    }
    // Directed, broadcast and all multicast. No promiscuous mode.
    if (link.capabilities & 1) request(control, 0x43, 0x0e);
    require(WinUsb_SetCurrentAlternateSetting(data.usb, link.alt), "Activate NCM data alternate");
    changed = true;
    USB_INTERFACE_DESCRIPTOR active{};
    require(WinUsb_QueryInterfaceSettings(data.usb, link.alt, &active), "Active alternate");
    bool in = false, out = false;
    for (Byte i = 0; i < active.bNumEndpoints; ++i) {
        WINUSB_PIPE_INFORMATION pipe{};
        require(WinUsb_QueryPipe(data.usb, link.alt, i, &pipe), "Query data pipe");
        if (pipe.PipeType != UsbdPipeTypeBulk) continue;
        if (pipe.PipeId == link.in && pipe.MaximumPacketSize == link.in_packet) in = true;
        if (pipe.PipeId == link.out && pipe.MaximumPacketSize == link.out_packet) out = true;
    }
    if (!in || !out) throw std::runtime_error("Active WinUSB pipes disagree with descriptors");
    UCHAR ignore_short = FALSE;
    require(WinUsb_SetPipePolicy(data.usb, link.in, IGNORE_SHORT_PACKETS,
                                sizeof(ignore_short), &ignore_short), "USB short packet policy");
    // RAW_IO permits concurrent host-controller reads. Only request it
    // for a packet-aligned buffer within the endpoint's transfer limit.
    ULONG maximum{}, length = sizeof(maximum);
    UCHAR enable = TRUE;
    const unsigned size = (limits.rx + link.in_packet - 1) / link.in_packet * link.in_packet;
    const bool direct = WinUsb_GetPipePolicy(data.usb, link.in, MAXIMUM_TRANSFER_SIZE, &length, &maximum)
        && size <= maximum && WinUsb_SetPipePolicy(data.usb, link.in, RAW_IO, sizeof(enable), &enable);
    std::cout << "USB IN reads: " << (direct ? "direct" : "standard") << '\n';
}

Session::~Session() {
    if (changed && !WinUsb_SetCurrentAlternateSetting(data.usb, 0))
        std::cerr << "Could not return data to idle. Reconnect the cable.\n";
}

namespace {
class Tap {
    Operation io;
    bool connected = false;
    ULONG control(DWORD code, ULONG value) {
        io.transfer(file, nullptr, 3000, "TAP control", [&](OVERLAPPED* ov) {
            return DeviceIoControl(file, code, &value, sizeof(value), &value, sizeof(value), nullptr, ov);
        });
        return value;
    }
public:
    Handle file;
    explicit Tap(const std::string& id)
        : file(CreateFileA(("\\\\.\\Global\\" + id + ".tap").c_str(),
                           GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_SYSTEM | FILE_FLAG_OVERLAPPED, nullptr)) {
        auto mtu = control(CTL_CODE(FILE_DEVICE_UNKNOWN, 3, METHOD_BUFFERED, FILE_ANY_ACCESS), 0);
        if (mtu != 1500) throw std::runtime_error("Need a dedicated TAP-Windows adapter with MTU 1500");
    }
    void media(bool up) {
        control(CTL_CODE(FILE_DEVICE_UNKNOWN, 6, METHOD_BUFFERED, FILE_ANY_ACCESS), up ? 1 : 0);
        connected = up;
    }
    ~Tap() {
        if (connected) try { media(false); }
        catch (...) { std::cerr << "Could not signal TAP link down\n"; }
    }
};

} // namespace

void run_bridge(Session& s, const std::string& id, HANDLE stop, bool& started) {
    Tap tap(id);
    Stats counters;
    counters.adapter = id;
    s.activate();
    tap.media(true);
    started = true;
    std::cout << "Bridge started. Waiting for traffic. Ctrl+C to stop." << std::endl;
    BulkPort port{s.data.file, s.data.usb, s.link, s.limits, WinUsb_ReadPipe, WinUsb_WritePipe};
    forward_frames(port, tap.file, stop, counters);
}

namespace {
constexpr auto stop_name = L"Local\\WinMacBridge-1867A0D2-Stop";
HANDLE shutdown_event;
BOOL WINAPI on_ctrl(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    SetEvent(shutdown_event);
    return TRUE;
}
}

int main(int argc, char** argv) try {
    const std::string cmd = argc > 1 ? argv[1] : "--connect";
    if (cmd == "--help") {
        std::cout << "WinMacBridge [--connect | --undo | --inspect | --probe | --run {tap-guid} [--retry] | --stop]\n";
        return 0;
    }
    if (cmd == "--check-setup") {
        easy::check_inbox_driver();
        return 0;
    }
    if (cmd == "--verify-tap") {
        easy::prepare_tap_package(false);
        return 0;
    }
    if (cmd == "--admin-setup" || cmd == "--admin-undo") {
        const bool remove = cmd == "--admin-undo";
        Handle lock(CreateMutexW(nullptr, FALSE, L"Global\\WinMacBridge-1867A0D2-Setup"));
        if (GetLastError() == ERROR_ALREADY_EXISTS) throw std::runtime_error("Setup already running");
        Handle guard(remove ? CreateEventW(nullptr, TRUE, FALSE, stop_name)
                            : CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (remove && GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("Stop WinMacBridge before restoring drivers.");
        if (!remove) inspect(find_config(true), &std::cout);
        easy::configure(remove);
        return 0;
    }
    if (cmd == "--undo") {
        easy::elevate(true);
        std::cout << "Setup removed. Reconnect the cable to refresh the original bindings.\n";
        return 0;
    }
    if (cmd == "--inspect") {
        inspect(find_config(true), &std::cout);
        return 0;
    }
    if (cmd == "--stop") {
        Handle stop(OpenEventW(EVENT_MODIFY_STATE, FALSE, stop_name));
        require(SetEvent(stop), "Signal bridge");
        return 0;
    }
    if (cmd == "--probe") {
        auto [ctl, data] = pair_paths();
        Session session(ctl, data);
        return 0;
    }
    const bool automatic = cmd == "--connect" && argc <= 2;
    const bool retry = argc == 4 && std::string(argv[3]) == "--retry";
    if (!automatic && (cmd != "--run" || (argc != 3 && !retry) ||
        !std::regex_match(argv[2], std::regex(R"(\{[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\})"))))
        throw std::runtime_error("Invalid arguments. See --help.");
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, stop_name));
    if (GetLastError() == ERROR_ALREADY_EXISTS) throw std::runtime_error("Bridge already running");
    std::string tap;
    if (automatic) {
        SetConsoleTitleW(L"WinMacBridge | USB Ethernet");
        std::cout << "WinMacBridge   /   Windows x64 preview\n\nChecking your Mac's USB connection...\n" << std::flush;
        if (!easy::ready()) {
            std::cout << "First setup needs administrator access. Review the driver choices before approving.\n" << std::flush;
            easy::elevate(false);
            std::cout << "Waiting for Windows to start the USB interfaces...\n" << std::flush;
            for (int attempt = 0; attempt < 60; ++attempt) {
                try { pair_paths(); break; } catch (const std::exception&) {}
                if (attempt == 9) std::cout << "Unplug and reconnect the cable to the same ports now.\n" << std::flush;
                Sleep(1000);
            }
        }
        tap = easy::dedicated_tap();
        if (tap.empty()) throw std::runtime_error("No dedicated TAP. Reopen WinMacBridge to finish setup.");
    } else tap = argv[2];
    shutdown_event = stop;
    require(SetConsoleCtrlHandler(on_ctrl, TRUE), "Console handler");
    bool started = false;
    while (WaitForSingleObject(stop, 0) == WAIT_TIMEOUT) {
        try {
            if (automatic && started && !easy::ready())
                throw std::runtime_error("Waiting for the original USB connection");
            auto [ctl, data] = pair_paths();
            Session session(ctl, data);
            run_bridge(session, tap, stop, started);
            break;
        } catch (const std::exception& e) {
            if (!retry && !(automatic && started)) throw;
            std::cerr << e.what() << ". Retrying in 3 seconds.\n";
            WaitForSingleObject(stop, 3000);
        }
    }
    SetConsoleCtrlHandler(on_ctrl, FALSE);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "WinMacBridge: " << e.what() << '\n';
    if (argc == 1 || std::string(argv[1]).starts_with("--admin-"))
        MessageBoxA(nullptr, e.what(), "WinMacBridge | Setup or connection stopped",
                    MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
    return 1;
}
