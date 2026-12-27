#include "windows.hpp"

#include <algorithm>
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
    explicit Channel(std::string name)
        : server(CreateNamedPipeA(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                                  FILE_FLAG_FIRST_PIPE_INSTANCE, PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE |
                                  PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 65536, 65536, 0, nullptr)),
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
};

BOOL WINAPI read_bulk(WINUSB_INTERFACE_HANDLE h, UCHAR pipe, PUCHAR buf, ULONG len, PULONG, LPOVERLAPPED ov) {
    check(pipe == 0x85);
    return ReadFile(h, buf, len, nullptr, ov);
}

BOOL WINAPI write_bulk(WINUSB_INTERFACE_HANDLE h, UCHAR pipe, PUCHAR buf, ULONG len, PULONG, LPOVERLAPPED ov) {
    check(pipe == 4);
    return WriteFile(h, buf, len, nullptr, ov);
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
        if (disconnect) require(DisconnectNamedPipe(bulk.server), "Simulated unplug");
        else SetEvent(stop);
        bool failed = false;
        try { pump.get(); } catch (const std::system_error&) { failed = true; }
        check(failed == disconnect);
        check(stats.rx == 128 && stats.tx == 128 && stats.invalid == 1 && stats.dropped == 1);
    } catch (...) {
        SetEvent(stop);
        throw;
    }
}
} // namespace

int main() try {
    exercise(true);
    exercise(false);
    std::cout << "Bidirectional forwarding, rejection, disconnect and restart passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
