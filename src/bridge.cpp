#include <winsock2.h>
#include <iphlpapi.h>
#include "operation.hpp"

#include <atomic>
#include <exception>
#include <iostream>
#include <thread>

using namespace ncm;

namespace {
// Read the routing table only. A route by itself cannot establish Internet access.
const char* route_status(const std::string& adapter) {
    ULONG size = 16384;
    Buffer info(size);
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(info.data());
        ULONG error = GetAdaptersAddresses(AF_INET, GAA_FLAG_INCLUDE_GATEWAYS, nullptr, list, &size);
        if (error == ERROR_BUFFER_OVERFLOW) {
            info.resize(size);
            continue;
        }
        if (error) break;
        for (auto item = list; item; item = item->Next) {
            if (!item->AdapterName || _stricmp(adapter.c_str(), item->AdapterName)) continue;
            if (!item->FirstUnicastAddress || !item->FirstGatewayAddress)
                return "Waiting for a DHCP address and gateway from the Mac.";
            DWORD index{};
            if (GetBestInterface(0x01010101, &index) != NO_ERROR) return "No IPv4 route yet.";
            return index == item->IfIndex ? "Windows selected USB for the IPv4 route to 1.1.1.1."
                                          : "USB has a gateway. Windows prefers another route to 1.1.1.1.";
        }
        break;
    }
    return "Waiting for the USB network adapter.";
}

void receive(const BulkPort& s, HANDLE tap, HANDLE halt, Stats& counters) {
    Operation io;
    const unsigned packet = s.link.in_packet;
    Buffer block((s.limits.rx + packet - 1) / packet * packet);
    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        auto n = io.transfer(s.file, halt, INFINITE, "USB read", [&](OVERLAPPED* ov) {
            return s.read(s.usb, s.link.in, block.data(), ULONG(block.size()), nullptr, ov);
        });
        if (!n) continue; // USB zero-length terminator
        ++counters.blocks;
        try {
            for (auto frame : decode(View(block).first(n), s.limits.rx)) {
                auto wrote = io.transfer(tap, halt, 3000, "TAP write", [&](OVERLAPPED* ov) {
                    return WriteFile(tap, frame.data(), DWORD(frame.size()), nullptr, ov);
                });
                if (wrote != frame.size()) throw std::runtime_error("Partial TAP write");
                ++counters.rx;
            }
        } catch (const std::invalid_argument& e) {
            if (++counters.invalid == 1) std::cerr << "First rejected NTB: " << e.what() << '\n';
        }
    }
}

void transmit(const BulkPort& s, HANDLE tap, HANDLE halt, Stats& counters) {
    Operation io;
    Buffer frame(16384), block;
    std::uint16_t seq = 0;
    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        auto n = io.transfer(tap, halt, INFINITE, "TAP read", [&](OVERLAPPED* ov) {
            return ReadFile(tap, frame.data(), DWORD(frame.size()), nullptr, ov);
        });
        if (n < 14 || n > max_frame) {
            ++counters.dropped;
            continue;
        }
        encode(block, View(frame).first(n), s.limits, s.link.out_packet, seq++);
        auto wrote = io.transfer(s.file, halt, 3000, "USB write", [&](OVERLAPPED* ov) {
            return s.write(s.usb, s.link.out, block.data(), ULONG(block.size()), nullptr, ov);
        });
        if (wrote != block.size()) throw std::runtime_error("Partial USB write");
        ++counters.tx;
    }
}
} // namespace

void Stats::show() const {
    if (!adapter.empty()) std::cout << route_status(adapter) << '\n';
    std::cout << "USB IN blocks=" << blocks.load() << " frames to TAP=" << rx.load()
              << " frames to USB=" << tx.load() << " invalid NTBs=" << invalid.load()
              << " dropped TAP frames=" << dropped.load() << std::endl;
}

void forward_frames(const BulkPort& s, HANDLE tap, HANDLE stop, Stats& counters) {
    Handle halt(CreateEventW(nullptr, TRUE, FALSE, nullptr));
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
