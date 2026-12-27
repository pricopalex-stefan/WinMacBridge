#pragma once

#include "ncm.hpp"

#include <windows.h>
#include <winioctl.h>
#include <usbioctl.h>
#include <winusb.h>
#include <atomic>
#include <stdexcept>
#include <string>
#include <system_error>

inline void require(BOOL ok, const char* action) {
    if (!ok) throw std::system_error(int(GetLastError()), std::system_category(), action);
}

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {
        require(h && h != INVALID_HANDLE_VALUE, "Opening Windows handle");
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { CloseHandle(value); }
    operator HANDLE() const { return value; }
};

struct UsbInterface {
    Handle file;
    WINUSB_INTERFACE_HANDLE usb{};
    explicit UsbInterface(const std::wstring& path);
    ~UsbInterface() { WinUsb_Free(usb); }
};

struct Session {
    UsbInterface control, data;
    ncm::Link link;
    ncm::Limits limits;
    Session(const std::wstring& ctl, const std::wstring& bulk);
    void activate();
    ~Session();
private:
    bool changed = false;
};

struct BulkPort {
    HANDLE file;
    WINUSB_INTERFACE_HANDLE usb;
    ncm::Link link;
    ncm::Limits limits;
    decltype(&WinUsb_ReadPipe) read;
    decltype(&WinUsb_WritePipe) write;
};

struct Stats {
    std::atomic_uint64_t rx{}, tx{}, invalid{}, dropped{}, blocks{};
    std::atomic_uint64_t rx_bytes{}, tx_bytes{}, out_blocks{};
    std::string adapter;
    void show(bool live = true);
private:
    ULONGLONG last_tick = GetTickCount64();
    std::uint64_t last_rx{}, last_tx{};
};

void forward_frames(const BulkPort& port, HANDLE tap, HANDLE stop, Stats& counters);
void run_bridge(Session& session, const std::string& tap, HANDLE stop, bool& started);
