#pragma once

#include <cstdint>
#include <iosfwd>
#include <span>
#include <utility>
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
    unsigned out_datagrams{}; // wNtbOutMaxDatagrams, zero means unspecified
};
Limits negotiate(View parameters);

// Take the longest already-available prefix that fits one NTB16.
constexpr unsigned max_batch = 16;
unsigned encode_batch(Buffer& block, std::span<const View> frames, const Limits& limits,
                      unsigned packet, std::uint16_t seq);
void encode(Buffer& block, View frame, const Limits& limits, unsigned packet, std::uint16_t seq);

// The list lasts until the next parse. Its views borrow the USB buffer.
class Decoder {
    std::vector<View> frames;
    std::vector<std::pair<unsigned, unsigned>> ranges;
    friend std::vector<View> decode(View, unsigned);
public:
    std::span<const View> parse(View block, unsigned max_block);
};
std::vector<View> decode(View block, unsigned max_block);
}
