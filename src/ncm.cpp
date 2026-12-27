#include "ncm.hpp"

#include <algorithm>
#include <bit>
#include <stdexcept>
#include <utility>

namespace ncm {
namespace {
unsigned word(View bytes, unsigned i) {
    return bytes[i] | (unsigned(bytes[i + 1]) << 8);
}
unsigned dword(View bytes, unsigned i) {
    return word(bytes, i) | (word(bytes, i + 2) << 16);
}
void put(Buffer& bytes, unsigned i, unsigned v) {
    bytes[i] = Byte(v);
    bytes[i + 1] = Byte(v >> 8);
}
bool valid_alignment(unsigned n) {
    return n >= 4 && n <= 32768 && std::has_single_bit(n);
}
void check_tx(const Limits& p) {
    if (!valid_alignment(p.divisor) || !valid_alignment(p.alignment) ||
        p.remainder >= p.divisor || p.tx < 2048 || p.tx > 65535)
        throw std::invalid_argument("Invalid NTB OUT constraints");
}
}

Limits negotiate(View p) {
    if (p.size() != 28 || word(p, 0) != 28 || !(word(p, 2) & 1))
        throw std::invalid_argument("Need 28-byte parameters with NTB16 support");
    const unsigned rx = dword(p, 4);
    if (rx < 2048) throw std::invalid_argument("NTB IN too small");
    Limits result{std::min(rx, 65535u), std::min(dword(p, 16), 65535u),
                  word(p, 20), word(p, 22), word(p, 24),
                  bool(word(p, 2) & 2), rx > 65535};
    check_tx(result);
    return result;
}

void encode(Buffer& b, View frame, const Limits& p, unsigned packet, std::uint16_t seq) {
    check_tx(p);
    if (frame.size() < 14 || frame.size() > max_frame || !packet)
        throw std::invalid_argument("Invalid Ethernet frame or USB packet size");

    // NDP alignment applies to the table. The other modulus applies to the
    // payload AFTER the Ethernet header, including for nonzero remainders.
    const unsigned table = (12 + p.alignment - 1) & ~(p.alignment - 1);
    const unsigned first = table + 16;
    const unsigned offset = first + ((p.remainder - first - 14) & (p.divisor - 1));
    const unsigned size = offset + unsigned(frame.size());
    if (size > p.tx) throw std::invalid_argument("Frame exceeds negotiated NTB OUT size");
    // Make the last USB packet short where possible, without adding bytes
    // to the Ethernet datagram. An exact maximum block needs no padding.
    const unsigned used = size + (size < p.tx && size % packet == 0 ? 1 : 0);
    b.assign(used, 0);
    std::copy_n("NCMH", 4, b.begin());
    put(b, 4, 12);
    put(b, 6, seq);
    put(b, 8, used);
    put(b, 10, table);
    std::copy_n("NCM0", 4, b.begin() + table);
    put(b, table + 4, 16);
    put(b, table + 8, offset);
    put(b, table + 10, unsigned(frame.size()));
    std::copy(frame.begin(), frame.end(), b.begin() + offset);
}

std::vector<View> decode(View b, unsigned max_block) {
    if (b.size() < 12 || b.size() > max_block || dword(b, 0) != 0x484d434e || word(b, 4) != 12)
        throw std::invalid_argument("Bad NTH16");
    const unsigned size = word(b, 8);
    if (size < 12 || size > b.size() ||
        !std::all_of(b.begin() + size, b.end(), [](Byte x) { return x == 0; }))
        throw std::invalid_argument("Invalid NTB boundary");

    std::vector<View> frames;
    std::vector<std::pair<unsigned, unsigned>> ranges{{0, 12}};
    unsigned tables = 0;
    for (unsigned t = word(b, 10); t; t = word(b, t + 6)) {
        if (++tables > 16 || t < 12 || t % 4 || t + 16 > size || dword(b, t) != 0x304d434e)
            throw std::invalid_argument("Bad NDP16 chain or unsupported CRC");
        const unsigned length = word(b, t + 4);
        if (length < 16 || length % 4 || t + length > size)
            throw std::invalid_argument("Invalid NDP length");
        ranges.emplace_back(t, t + length);
        bool terminated = false;
        for (unsigned i = t + 8; i < t + length; i += 4) {
            unsigned start = word(b, i), n = word(b, i + 2);
            if (!start && !n) {
                terminated = true;
                continue;
            }
            if (terminated || start < 12 || n < 14 || n > max_frame ||
                start + n > size || frames.size() >= 512)
                throw std::invalid_argument("Bad Ethernet datagram");
            frames.push_back(b.subspan(start, n));
            ranges.emplace_back(start, start + n);
        }
        if (!terminated) throw std::invalid_argument("Missing NDP terminator");
    }
    if (frames.empty()) throw std::invalid_argument("Empty NTB");
    // Validate all tables before delivering any frames, including a frame
    // that aliases the metadata of a later NDP.
    std::sort(ranges.begin(), ranges.end());
    for (std::size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i].first < ranges[i - 1].second)
            throw std::invalid_argument("Overlapping NTB regions");
    return frames;
}
}
