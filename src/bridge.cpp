#include <winsock2.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <algorithm>
#include <array>
#include <iomanip>
#include "operation.hpp"

#include <atomic>
#include <exception>
#include <iostream>
#include <thread>

using namespace ncm;

namespace {
// Probe only the directly connected IPv4 gateway on this specific TAP.
// This runs on the reporting thread. Neither packet worker waits on ICMP.
void gateway_latency(const IP_ADAPTER_ADDRESSES& item) {
    auto gateway = item.FirstGatewayAddress;
    while (gateway && gateway->Address.lpSockaddr->sa_family != AF_INET) gateway = gateway->Next;
    auto source = item.FirstUnicastAddress;
    while (source && (source->Address.lpSockaddr->sa_family != AF_INET ||
                      source->DadState != IpDadStatePreferred)) source = source->Next;
    if (!gateway || !source) return;
    auto ipv4 = [](const SOCKET_ADDRESS& a) {
        return reinterpret_cast<const sockaddr_in*>(a.lpSockaddr)->sin_addr.s_addr;
    };
    const auto src = ipv4(source->Address), dest = ipv4(gateway->Address);
    MIB_IPFORWARDROW route{};
    if (!src || !dest || GetBestRoute(dest, src, &route) != NO_ERROR ||
        route.dwForwardIfIndex != item.IfIndex || route.dwForwardType != MIB_IPROUTE_TYPE_DIRECT) return;
    HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) return;
    char data[] = "WinMacBridge";
    alignas(ICMP_ECHO_REPLY) BYTE response[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 32]{};
    auto replies = IcmpSendEcho2Ex(icmp, nullptr, nullptr, nullptr, src, dest,
                                  data, WORD(sizeof(data)), nullptr, response, DWORD(sizeof(response)), 200);
    IcmpCloseHandle(icmp);
    const auto& echo = *reinterpret_cast<const ICMP_ECHO_REPLY*>(response);
    std::cout << "PC to gateway RTT: ";
    if (!replies || echo.Status != IP_SUCCESS || echo.Address != dest) std::cout << "no reply";
    else if (!echo.RoundTripTime) std::cout << "<1 ms";
    else std::cout << echo.RoundTripTime << " ms";
    std::cout << '\n';
}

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
            gateway_latency(*item);
            DWORD index{};
            if (GetBestInterface(0x01010101, &index) != NO_ERROR) return "No IPv4 route yet.";
            return index == item->IfIndex ? "Windows selected USB for the IPv4 route to 1.1.1.1."
                                          : "USB has a gateway. Windows prefers another route to 1.1.1.1.";
        }
        break;
    }
    return "Waiting for the USB network adapter.";
}

// Keep the buffer alive until its submitted operation is complete or cancelled.
struct Slot {
    Buffer bytes;
    Operation io;
};

void receive(const BulkPort& s, HANDLE tap, HANDLE halt, Stats& counters) {
    std::array<Slot, 4> reads;
    // Declared after reads so pending TAP writes drain before their borrowed
    // USB buffers are destroyed, including when a later submission fails.
    std::array<Operation, 8> writes;
    Decoder decoder;
    const unsigned packet = s.link.in_packet;
    const unsigned capacity = (s.limits.rx + packet - 1) / packet * packet;
    auto post = [&](Slot& slot) {
        slot.io.submit(s.file, "USB read", [&](OVERLAPPED* ov) {
            return s.read(s.usb, s.link.in, slot.bytes.data(), capacity, nullptr, ov);
        });
    };
    for (auto& slot : reads) {
        slot.bytes.resize(capacity);
        post(slot);
    }
    std::size_t next = 0;
    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        auto& slot = reads[next];
        next = (next + 1) % reads.size();
        auto n = slot.io.finish(halt, INFINITE);
        if (n) {
            ++counters.blocks;
            try {
                auto frames = decoder.parse(View(slot.bytes).first(n), s.limits.rx);
                while (!frames.empty()) {
                    auto group = frames.first(std::min(frames.size(), writes.size()));
                    for (std::size_t i = 0; i < group.size(); ++i) {
                        auto frame = group[i];
                        writes[i].submit(tap, "TAP write", [&](OVERLAPPED* ov) {
                            return WriteFile(tap, frame.data(), DWORD(frame.size()), nullptr, ov);
                        });
                    }
                    std::uint64_t bytes = 0;
                    for (std::size_t i = 0; i < group.size(); ++i) {
                        if (writes[i].finish(halt, 3000) != group[i].size())
                            throw std::runtime_error("Partial TAP write");
                        bytes += group[i].size();
                    }
                    counters.rx += group.size();
                    counters.rx_bytes += bytes;
                    frames = frames.subspan(group.size());
                }
            } catch (const std::invalid_argument& e) {
                if (++counters.invalid == 1) std::cerr << "First rejected NTB: " << e.what() << '\n';
            }
        }
        post(slot); // Includes a possible USB zero-length terminator.
    }
}

void transmit(const BulkPort& s, HANDLE tap, HANDLE halt, Stats& counters) {
    std::array<Slot, max_batch> reads;
    struct Output : Slot {
        unsigned count{}, payload{};
    };
    std::array<Output, 2> writes;
    std::size_t next = 0, oldest = 0, pending = 0;
    std::uint16_t seq = 0;
    auto post = [&](Slot& slot) {
        slot.io.submit(tap, "TAP read", [&](OVERLAPPED* ov) {
            return ReadFile(tap, slot.bytes.data(), DWORD(slot.bytes.size()), nullptr, ov);
        });
    };
    auto retire = [&] {
        auto& out = writes[oldest];
        if (out.io.finish(halt, 3000) != out.bytes.size()) throw std::runtime_error("Partial USB write");
        counters.tx += out.count;
        counters.tx_bytes += out.payload;
        ++counters.out_blocks;
        oldest = (oldest + 1) % writes.size();
        --pending;
    };
    for (auto& slot : reads) {
        slot.bytes.resize(16384);
        post(slot);
    }
    for (auto& out : writes) out.bytes.reserve(s.limits.tx);

    while (WaitForSingleObject(halt, 0) == WAIT_TIMEOUT) {
        // A final write must still be checked when the source becomes idle.
        if (pending) {
            if (pending == writes.size() || writes[oldest].io.ready()) {
                retire();
                continue;
            }
            if (!reads[next].io.ready()) {
                HANDLE events[]{halt, writes[oldest].io.signal(), reads[next].io.signal()};
                DWORD result = WaitForMultipleObjects(3, events, FALSE, 3000);
                if (result == WAIT_OBJECT_0) return;
                if (result == WAIT_OBJECT_0 + 1) { retire(); continue; }
                if (result != WAIT_OBJECT_0 + 2) throw std::runtime_error("USB write timed out or wait failed");
            }
        }

        // Wait for the first packet only. Snapshot the ready prefix in
        // submission order so a single packet never waits for a batch timer.
        std::array<View, max_batch> group;
        std::size_t count = 0, consumed = 0;
        do {
            auto& in = reads[(next + consumed) % reads.size()];
            auto n = in.io.finish(halt, INFINITE);
            if (n < 14 || n > max_frame) ++counters.dropped;
            else group[count++] = View(in.bytes).first(n);
            ++consumed;
        } while (consumed < reads.size() && reads[(next + consumed) % reads.size()].io.ready());

        auto frames = std::span<const View>(group).first(count);
        while (!frames.empty()) {
            if (pending == writes.size()) retire();
            auto& out = writes[(oldest + pending) % writes.size()];
            out.count = encode_batch(out.bytes, frames, s.limits, s.link.out_packet, seq++);
            out.payload = 0;
            for (auto frame : frames.first(out.count)) out.payload += unsigned(frame.size());
            out.io.submit(s.file, "USB write", [&](OVERLAPPED* ov) {
                return s.write(s.usb, s.link.out, out.bytes.data(), ULONG(out.bytes.size()), nullptr, ov);
            });
            ++pending;
            frames = frames.subspan(out.count);
        }
        for (std::size_t i = 0; i < consumed; ++i) {
            post(reads[next]);
            next = (next + 1) % reads.size();
        }
    }
}
} // namespace

void Stats::show(bool live) {
    if (live && !adapter.empty()) {
        auto now = GetTickCount64();
        auto down = rx_bytes.load(), up = tx_bytes.load();
        if (now > last_tick) {
            const double scale = 8.0 / (1000.0 * double(now - last_tick));
            std::cout << std::fixed << std::setprecision(2)
                      << "Download " << double(down - last_rx) * scale
                      << " Mbps | Upload " << double(up - last_tx) * scale << " Mbps\n";
        }
        last_tick = now;
        last_rx = down;
        last_tx = up;
        std::cout << route_status(adapter) << '\n';
    }
    std::cout << "USB IN blocks=" << blocks.load() << " frames to TAP=" << rx.load()
              << " OUT blocks=" << out_blocks.load() << " frames to USB=" << tx.load() << " invalid NTBs=" << invalid.load()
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
    counters.show(false);
    for (auto& error : errors) if (error) std::rethrow_exception(error);
}
