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
                  bool(word(p, 2) & 2), rx > 65535, word(p, 26)};
    check_tx(result);
    return result;
}

unsigned encode_batch(Buffer& b, std::span<const View> frames, const Limits& p,
                      unsigned packet, std::uint16_t seq) {
    check_tx(p);
    if (frames.empty() || !packet) throw std::invalid_argument("No frames or invalid USB packet size");
    const unsigned limit = p.out_datagrams ? std::min(p.out_datagrams, max_batch) : max_batch;
    const unsigned table = (12 + p.alignment - 1) & ~(p.alignment - 1);
    const auto stride = [&](unsigned n) { return (n + p.divisor - 1) & ~(p.divisor - 1); };

    // Each extra pointer can move the start of the payload. The distance
    // between adjacent frames stays constant since their residues match.
    unsigned count = 0, first = 0, size = 0, preceding = 0;
    for (auto frame : frames.first(std::min<std::size_t>(limit, frames.size()))) {
        if (frame.size() < 14 || frame.size() > max_frame)
            throw std::invalid_argument("Invalid Ethernet frame");
        const auto n = unsigned(frame.size());
        const auto end = table + 16 + 4 * count; // includes terminating entry
        const auto offset = end + ((p.remainder - end - 14) & (p.divisor - 1));
        if (offset + preceding + n > p.tx) break;
        first = offset;
        size = offset + preceding + n;
        preceding += stride(n);
        ++count;
    }
    if (!count) throw std::invalid_argument("Frame exceeds negotiated NTB OUT size");
    // Make the last packet short unless the block fills the negotiated maximum.
    const unsigned used = size + (size < p.tx && size % packet == 0 ? 1 : 0);
    b.resize(used);
    std::fill_n(b.begin(), first, Byte{});
    std::copy_n("NCMH", 4, b.begin());
    put(b, 4, 12);
    put(b, 6, seq);
    put(b, 8, used);
    put(b, 10, table);
    std::copy_n("NCM0", 4, b.begin() + table);
    put(b, table + 4, 12 + 4 * count);
    unsigned offset = first;
    for (unsigned i = 0; i < count; ++i) {
        const auto n = unsigned(frames[i].size());
        put(b, table + 8 + 4 * i, offset);
        put(b, table + 10 + 4 * i, n);
        std::copy_n(frames[i].data(), n, b.data() + offset);
        const auto next = i + 1 == count ? used : offset + stride(n);
        std::fill(b.data() + offset + n, b.data() + next, Byte{});
        offset = next;
    }
    return count;
}

void encode(Buffer& b, View frame, const Limits& p, unsigned packet, std::uint16_t seq) {
    encode_batch(b, {&frame, 1}, p, packet, seq);
}

std::vector<View> decode(View block, unsigned max_block) {
    Decoder decoder;
    decoder.parse(block, max_block);
    return std::move(decoder.frames);
}

std::span<const View> Decoder::parse(View b, unsigned max_block) {
    frames.clear();
    ranges.clear();
    ranges.emplace_back(0, 12);
    if (b.size() < 12 || b.size() > max_block || dword(b, 0) != 0x484d434e || word(b, 4) != 12)
        throw std::invalid_argument("Bad NTH16");
    const unsigned size = word(b, 8);
    if (size < 12 || size > b.size() ||
        !std::all_of(b.begin() + size, b.end(), [](Byte x) { return x == 0; }))
        throw std::invalid_argument("Invalid NTB boundary");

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
