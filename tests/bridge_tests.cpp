#include "windows.hpp"

#include <algorithm>
#include <array>
#include <future>
#include <iostream>

using namespace ncm;

namespace {
void check(bool ok) {
    if (!ok) throw std::runtime_error("Simulated packet or counter mismatch");
}

// Two Windows message pipes replace hardware only at the I/O boundary.
// The bridge still uses real OVERLAPPED completion events and cancellation.
struct Channel {
    Handle server, client;
    explicit Channel(std::string name, DWORD capacity = 65536)
        : server(CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                                  FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE |
                                  PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, capacity, 65536, 0, nullptr)),
          client(CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr)) {
        DWORD mode = PIPE_READMODE_MESSAGE;
        require(SetNamedPipeHandleState(client, &mode, nullptr, nullptr), "Pipe mode");
    }
    void send(View bytes) {
        DWORD written{};
        require(WriteFile(client, bytes.data(), DWORD(bytes.size()), &written, nullptr), "Send fixture");
        check(written == bytes.size());
    }
    Buffer read() {
        Buffer buffer(65536);
        DWORD bytes{};
        require(ReadFile(client, buffer.data(), DWORD(buffer.size()), &bytes, nullptr), "Receive fixture");
        buffer.resize(bytes);
        return buffer;
    }
    bool has_output() {
        DWORD available{};
        require(PeekNamedPipe(client, nullptr, 0, nullptr, &available, nullptr), "Check pending output");
        return available != 0;
    }
};

BOOL WINAPI read_bulk(WINUSB_INTERFACE_HANDLE h, UCHAR pipe, PUCHAR buf, ULONG len, PULONG, LPOVERLAPPED ov) {
    check(pipe == 0x85);
    return ReadFile(h, buf, len, nullptr, ov);
}

BOOL WINAPI write_bulk(WINUSB_INTERFACE_HANDLE h, UCHAR pipe, PUCHAR buf, ULONG len, PULONG, LPOVERLAPPED ov) {
    check(pipe == 4);
    return WriteFile(h, buf, len, nullptr, ov);
}

void wait_for_counts(const Stats& stats, unsigned frames) {
    // The test client may read the last frame before the worker records it.
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        if (stats.rx == frames && stats.tx == frames) return;
        Sleep(1);
    }
    throw std::runtime_error("Worker did not account for the last frame");
}

void exercise(bool disconnect) {
    const auto name = "\\\\.\\pipe\\WinMacBridge-test-" + std::to_string(GetCurrentProcessId());
    Channel bulk(name + "-bulk"), tap(name + "-tap");
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Link endpoints{};
    endpoints.in = 0x85;
    endpoints.out = 4;
    endpoints.in_packet = endpoints.out_packet = 512;
    const Limits limits{32764,32764,4,0,4,false,false};
    const BulkPort usb{bulk.server, bulk.server, endpoints, limits, read_bulk, write_bulk};
    Stats stats;
    auto pump = std::async(std::launch::async, [&]{ forward_frames(usb, tap.server, stop, stats); });
    try {
        bulk.send(Buffer(16)); // malformed NTB
        tap.send(Buffer(1515)); // oversized frame
        for (unsigned i = 0; i < 128; ++i) {
            Buffer from_mac(i % 2 ? 1514 : 64, Byte(i));
            Buffer from_pc(i % 2 ? 482 : 42, Byte(255 - i));
            Buffer block;
            encode(block, from_mac, limits, 512, std::uint16_t(i));
            bulk.send(block);
            tap.send(from_pc);
            check(tap.read() == from_mac);
            const auto response = bulk.read();
            auto frames = decode(response, limits.rx);
            check(response[6] == i && frames.size() == 1 &&
                  std::equal(from_pc.begin(), from_pc.end(), frames[0].begin(), frames[0].end()));
        }
        wait_for_counts(stats, 128);
        if (disconnect) require(DisconnectNamedPipe(bulk.server), "Simulated unplug");
        else SetEvent(stop);
        bool failed = false;
        try { pump.get(); } catch (const std::system_error&) { failed = true; }
        check(failed == disconnect);
        check(stats.rx == 128 && stats.tx == 128 && stats.invalid == 1 && stats.dropped == 1);
        check(stats.rx_bytes == 64 * (1514 + 64) && stats.tx_bytes == 64 * (482 + 42));
    } catch (...) {
        SetEvent(stop);
        throw;
    }
}

// Preload both sides before starting the workers. This makes the first
// upload batch deterministic without introducing a delay in the bridge.
void burst(unsigned device_limit) {
    const auto name = "\\\\.\\pipe\\WinMacBridge-burst-" + std::to_string(GetCurrentProcessId());
    Channel bulk(name + "-bulk"), tap(name + "-tap");
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Link link{};
    link.in = 0x85;
    link.out = 4;
    link.in_packet = link.out_packet = 512;
    Limits p{32764,32764,4,0,4,false,false,device_limit};
    const BulkPort usb{bulk.server, bulk.server, link, p, read_bulk, write_bulk};
    Stats stats;
    std::array<Buffer, max_batch> input;
    std::array<View, max_batch> views;
    for (unsigned i = 0; i < max_batch; ++i) {
        input[i].assign(1514, Byte(i + 1));
        views[i] = input[i];
    }
    Buffer block;
    auto incoming = p;
    incoming.out_datagrams = 0;
    check(encode_batch(block, views, incoming, 512, 0) == max_batch);
    auto feed = [&] {
        for (auto v : views) tap.send(v);
        bulk.send(block);
    };
    feed();
    auto pump = std::async(std::launch::async, [&]{ forward_frames(usb, tap.server, stop, stats); });
    try {
        unsigned sequence = 0;
        constexpr unsigned rounds = 128;
        for (unsigned round = 0; round < rounds; ++round) {
            if (round) feed();
            for (auto& expected : input) check(tap.read() == expected);
            unsigned index = 0;
            while (index < input.size()) {
                auto result = bulk.read();
                auto frames = decode(result, p.tx);
                check((result[6] | (unsigned(result[7]) << 8)) == sequence++);
                check(frames.size() <= device_limit);
                for (auto v : frames) {
                    check(index < input.size() && std::ranges::equal(v, input[index]));
                    ++index;
                }
            }
            if (!round) check(sequence == (max_batch + device_limit - 1) / device_limit);
        }
        const unsigned total = rounds * max_batch;
        wait_for_counts(stats, total);
        SetEvent(stop);
        pump.get();
        check(stats.tx == total && stats.rx == total && stats.out_blocks == sequence);
        check(stats.rx_bytes == total * 1514 && stats.tx_bytes == total * 1514);
        std::cout << total << " frames per direction, OUT limit " << device_limit
                  << ", USB writes " << sequence << '\n';
    } catch (...) {
        SetEvent(stop);
        throw;
    }
}

void stop_under_load() {
    const auto name = "\\\\.\\pipe\\WinMacBridge-busy-" + std::to_string(GetCurrentProcessId());
    Channel bulk(name + "-bulk", 4096), tap(name + "-tap", 4096);
    Handle stop(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Link link{};
    link.in = 0x85;
    link.out = 4;
    link.in_packet = link.out_packet = 512;
    Limits p{32764,32764,4,0,4,false,false,1};
    const BulkPort usb{bulk.server, bulk.server, link, p, read_bulk, write_bulk};
    Stats stats;
    Buffer block, frame(max_frame, 7);
    encode(block, frame, p, 512, 0);
    for (unsigned i = 0; i < 32; ++i) {
        bulk.send(block);
        tap.send(frame);
    }
    // Leave both output pipes unread, forcing outstanding writes at stop.
    auto pump = std::async(std::launch::async, [&]{ forward_frames(usb, tap.server, stop, stats); });
    try {
        for (unsigned i = 0; i < 500 && (!bulk.has_output() || !tap.has_output()); ++i) Sleep(1);
        check(bulk.has_output() && tap.has_output());
        SetEvent(stop);
        pump.get();
    } catch (...) {
        SetEvent(stop);
        throw;
    }
}
} // namespace

int main() try {
    exercise(true);
    exercise(false);
    burst(1);
    burst(3);
    burst(max_batch);
    stop_under_load();
    std::cout << "Bidirectional forwarding, rejection, disconnect and restart passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
