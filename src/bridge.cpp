#include "windows.hpp"

#include <atomic>
#include <exception>
#include <iostream>
#include <thread>

using namespace ncm;

namespace {
struct Cancelled {};

// One reusable manual-reset event per worker. The caller retains the buffer
// until the operation completes, even after a timeout, stop or disconnect.
class Operation {
    Handle event{CreateEventW(nullptr, TRUE, FALSE, nullptr)};
public:
    template<typename Start>
    DWORD transfer(HANDLE file, HANDLE cancel, DWORD timeout, const char* label, Start start) {
        ResetEvent(event);
        OVERLAPPED ov{};
        ov.hEvent = event;
        DWORD bytes = 0;
        if (!start(&ov)) {
            if (GetLastError() != ERROR_IO_PENDING) require(FALSE, label);
            HANDLE events[]{event, cancel};
            auto status = WaitForMultipleObjects(cancel ? 2 : 1, events, FALSE, timeout);
            if (status != WAIT_OBJECT_0) {
                CancelIoEx(file, &ov);
                GetOverlappedResult(file, &ov, &bytes, TRUE);
                if (status == WAIT_OBJECT_0 + 1) throw Cancelled{};
                throw std::runtime_error(std::string(label) + " timed out or wait failed");
            }
        }
        require(GetOverlappedResult(file, &ov, &bytes, TRUE), label);
        return bytes;
    }
};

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

struct Stats {
    std::atomic_uint64_t rx{}, tx{}, invalid{}, dropped{}, blocks{};
    void show() const {
        std::cout << "USB IN blocks=" << blocks.load() << " frames to TAP=" << rx.load()
                  << " frames to USB=" << tx.load() << " invalid NTBs=" << invalid.load()
                  << " dropped TAP frames=" << dropped.load() << std::endl;
    }
};

void receive(Session& s, Tap& tap, HANDLE halt, Stats& counters) {
    Operation io;
    const unsigned packet = s.link.in_packet;
    Buffer block((s.limits.rx + packet - 1) / packet * packet);
    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        auto n = io.transfer(s.data.file, halt, INFINITE, "USB read", [&](OVERLAPPED* ov) {
            return WinUsb_ReadPipe(s.data.usb, s.link.in, block.data(), ULONG(block.size()), nullptr, ov);
        });
        if (!n) continue; // USB zero-length terminator
        ++counters.blocks;
        try {
            for (auto frame : decode(View(block).first(n), s.limits.rx)) {
                auto wrote = io.transfer(tap.file, halt, 3000, "TAP write", [&](OVERLAPPED* ov) {
                    return WriteFile(tap.file, frame.data(), DWORD(frame.size()), nullptr, ov);
                });
                if (wrote != frame.size()) throw std::runtime_error("Partial TAP write");
                ++counters.rx;
            }
        } catch (const std::invalid_argument& e) {
            if (++counters.invalid == 1) std::cerr << "First rejected NTB: " << e.what() << '\n';
        }
    }
}

void transmit(Session& s, Tap& tap, HANDLE halt, Stats& counters) {
    Operation io;
    Buffer frame(16384), block;
    std::uint16_t seq = 0;
    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        auto n = io.transfer(tap.file, halt, INFINITE, "TAP read", [&](OVERLAPPED* ov) {
            return ReadFile(tap.file, frame.data(), DWORD(frame.size()), nullptr, ov);
        });
        if (n < 14 || n > max_frame) {
            ++counters.dropped;
            continue;
        }
        encode(block, View(frame).first(n), s.limits, s.link.out_packet, seq++);
        auto wrote = io.transfer(s.data.file, halt, 3000, "USB write", [&](OVERLAPPED* ov) {
            return WinUsb_WritePipe(s.data.usb, s.link.out, block.data(), ULONG(block.size()), nullptr, ov);
        });
        if (wrote != block.size()) throw std::runtime_error("Partial USB write");
        ++counters.tx;
    }
}
} // namespace

void run_bridge(Session& s, const std::string& id, HANDLE stop) {
    Tap tap(id);
    Handle halt(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Stats counters;
    s.activate();
    tap.media(true);
    std::cout << "Bridge started. Waiting for traffic. Ctrl+C to stop." << std::endl;
    std::exception_ptr errors[2]{};
    auto worker = [&](unsigned i) {
        try {
            (i == 0 ? receive : transmit)(s, tap, halt, counters);
        } catch (const Cancelled&) {
        } catch (...) {
            errors[i] = std::current_exception();
        }
        SetEvent(halt);
    };
    std::thread incoming(worker, 0);
    std::thread outgoing;
    try {
        outgoing = std::thread(worker, 1);
        HANDLE events[]{stop, halt};
        while (WaitForMultipleObjects(2, events, FALSE, 5000) == WAIT_TIMEOUT) counters.show();
    } catch (...) {
        SetEvent(halt);
        incoming.join();
        if (outgoing.joinable()) outgoing.join();
        throw;
    }
    SetEvent(halt);
    incoming.join();
    outgoing.join();
    counters.show();
    for (auto& error : errors) if (error) std::rethrow_exception(error);
}
