#pragma once

#include <cstdint>
#include <iosfwd>
#include <span>
#include <vector>

namespace ncm {
using Byte = std::uint8_t;
using Buffer = std::vector<Byte>;
using View = std::span<const Byte>;
constexpr unsigned max_frame = 1514; // Ethernet II, no VLAN tag or FCS

struct Link {
    Byte alt{}, in{}, out{}, capabilities{};
    unsigned in_packet{}, out_packet{}, segment{};
    bool notifications{};
};

// Walk the entire configuration. Only the public 00/01 pair is eligible.
Link inspect(View config, std::ostream* log = nullptr);

struct Limits {
    unsigned rx{}, tx{}, divisor{}, remainder{}, alignment{};
    bool dual_format{}, resize_rx{};
};
Limits negotiate(View parameters);

// Single-frame transmit to avoid waiting for a batch. Views returned by
// decode borrow the USB buffer until the next transfer reuses it.
void encode(Buffer& block, View frame, const Limits& limits, unsigned packet, std::uint16_t seq);
std::vector<View> decode(View block, unsigned max_block);
}
