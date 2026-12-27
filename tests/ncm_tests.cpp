#include "ncm.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <source_location>
#include <stdexcept>
#include <string>

using namespace ncm;

static unsigned checks;
static void check(bool result, std::source_location where = std::source_location::current()) {
    ++checks;
    if (!result) throw std::runtime_error("Protocol check failed at line " + std::to_string(where.line()));
}
template<class F> void reject(F fn) {
    try { fn(); }
    catch (const std::invalid_argument&) { check(true); return; }
    check(false);
}

static void descriptors() {
    // Synthetic public pair plus an unrelated auxiliary function. Endpoint
    // addresses and alternate deliberately differ from common examples.
    Buffer c{
        9,2,0,0,4,1,0,192,0,
        9,4,0,0,0,2,13,0,0,
        5,36,6,0,1, 6,36,26,0,1,1,
        9,4,1,0,0,10,0,1,0, 9,4,1,2,2,10,0,1,0,
        7,5,0x85,2,0,2,0, 7,5,4,2,0,2,0,
        9,4,2,0,0,2,13,0,0, 9,4,3,0,2,10,0,1,0,
        7,5,0x82,2,0,2,0, 7,5,2,2,0,2,0
    };
    c[2] = Byte(c.size());
    const Link link = inspect(c);
    check(!link.notifications && link.in == 0x85 && link.out == 4 && link.alt == 2);
    check(link.out_packet == 512 && link.capabilities == 1);
    for (unsigned i = 0; i < c.size(); ++i)
        reject([&]{ inspect(View(c).first(i)); });
    for (auto index : {9, 14, 22, 29, 49, 56}) {
        auto bad = c;
        bad[index] = 0;
        reject([&]{ inspect(bad); });
    }
    c[13] = 1;
    c.insert(c.begin() + 29, {7,5,0x89,3,16,0,8});
    c[2] = Byte(c.size());
    check(inspect(c).notifications);
}

static void parameters() {
    Buffer p{28,0,3,0,252,127,0,0,4,0,0,0,4,0,0,0,252,127,0,0,4,0,0,0,4,0,0,2};
    auto limits = negotiate(p);
    check(limits.rx == 32764 && limits.tx == 32764 && limits.dual_format && !limits.resize_rx);
    check(limits.out_datagrams == 512);
    p[27] = 0;
    p[26] = 3;
    check(negotiate(p).out_datagrams == 3);
    p[6] = 1;
    check(negotiate(p).resize_rx);
    for (auto i : {0, 2, 20, 24}) {
        auto bad = p;
        bad[i] = 0;
        reject([&]{ negotiate(bad); });
    }
    p[22] = 4;
    reject([&]{ negotiate(p); });
    reject([&]{ negotiate({}); });
}

static void packets() {
    // Hand-built, two chained NDPs. The second follows the first datagram.
    Buffer ntb{'N','C','M','H',12,0,1,0,74,0,12,0,
               'N','C','M','0',16,0,44,0,28,0,14,0,0,0,0,0};
    ntb.resize(44);
    ntb.insert(ntb.end(), {'N','C','M','0',16,0,0,0,60,0,14,0,0,0,0,0});
    ntb.resize(74);
    ntb[41] = 6;
    ntb[73] = 8;
    auto frames = decode(ntb, 74);
    check(frames.size() == 2 && frames[0][13] == 6 && frames[1][13] == 8);
    for (auto [i, v] : std::vector<std::pair<int, int>>{
        {0,0},{4,11},{8,75},{8,73},{10,0},{10,13},{15,'1'},{16,15},{16,48},
        {18,12},{20,16},{20,40},{22,0},{24,1},{50,12},{52,28},{54,15},{56,60}
    }) {
        auto bad = ntb;
        bad[i] = Byte(v);
        reject([&]{ decode(bad, 74); });
    }
    reject([&]{ decode(ntb, 73); });
    ntb.push_back(1);
    reject([&]{ decode(ntb, 75); });
    ntb.back() = 0;
    check(decode(ntb, 75).size() == 2);

    Limits p{32764,32764,4,0,4,false,false};
    Buffer b, f(482, 7);
    encode(b, f, p, 512, 65535);
    check(b.size() == 513 && b[6] == 255 && b[7] == 255);
    for (unsigned i = 0; i < b.size(); ++i)
        reject([&]{ decode(View(b).first(i), p.rx); });
    reject([&]{ encode(b, Buffer(1515), p, 512, 0); });
    reject([&]{ encode(b, Buffer(13), p, 512, 0); });

    std::mt19937 rng(0x1905);
    for (unsigned i = 0; i < 10000; ++i) {
        f.resize(14 + rng() % 1501);
        for (auto& x : f) x = Byte(rng());
        p.divisor = 4u << (rng() % 5);
        p.remainder = unsigned(rng()) % p.divisor;
        p.alignment = 4u << (rng() % 6);
        encode(b, f, p, 512, std::uint16_t(i));
        auto decoded = decode(b, p.rx);
        check(decoded.size() == 1 && std::equal(f.begin(), f.end(), decoded[0].begin(), decoded[0].end()));
        check((decoded[0].data() - b.data() + 14) % p.divisor == p.remainder);
        check(b[10] % p.alignment == 0);
        b[rng() % b.size()] ^= Byte(rng());
        try {
            for (auto v : decode(b, p.rx)) check(v.size() >= 14 && v.size() <= max_frame);
        } catch (const std::invalid_argument&) {}
    }
}

static void batches() {
    std::array<Buffer, max_batch + 3> saved;
    std::array<View, max_batch + 3> views;
    Buffer block(65535, 0xff);
    Decoder decoder;
    Limits p{32764,32764,4,0,4,false,false,0};
    for (unsigned i = 0; i < saved.size(); ++i) {
        saved[i].assign(max_frame, Byte(8 + i));
        views[i] = saved[i];
    }
    check(encode_batch(block, views, p, 512, 65535) == max_batch);
    check(block[6] == 255 && block[7] == 255);
    p.out_datagrams = 3;
    check(encode_batch(block, views, p, 512, 0) == 3);
    p.tx = 2048;
    check(encode_batch(block, views, p, 512, 1) == 1);
    reject([&]{ encode_batch(block, {}, p, 512, 2); });
    reject([&]{ encode_batch(block, views, p, 0, 3); });
    p.alignment = 2048;
    reject([&]{ encode_batch(block, views, p, 512, 4); });
    p.alignment = 4;
    p.out_datagrams = 2;
    views[0] = views[0].first(66);
    views[1] = views[1].first(410);
    check(encode_batch(block, views, p, 512, 5) == 2);
    check(block.size() == 513 && !block.back() && !block[100] && !block[101]);
    block[24] = block[20]; // second pointer now aliases the first frame
    reject([&]{ decoder.parse(block, p.rx); });

    std::mt19937 gen(190503);
    for (unsigned i = 0; i < 5000; ++i) {
        p.tx = 2048u + unsigned(gen() % 63488);
        p.alignment = 4u << (gen() % 6);
        p.divisor = 4u << (gen() % 6);
        p.remainder = unsigned(gen() % p.divisor);
        p.out_datagrams = unsigned(gen() % 21);
        for (std::size_t j = 0; j < views.size(); ++j)
            views[j] = View(saved[j]).first(14 + gen() % 1501);
        auto remaining = std::span<const View>(views);
        while (!remaining.empty()) {
            unsigned n = encode_batch(block, remaining, p, 512, std::uint16_t(i));
            check(n && n <= max_batch && n <= remaining.size());
            check(!p.out_datagrams || n <= p.out_datagrams);
            check(block.size() <= p.tx && (block.size() == p.tx || block.size() % 512));
            check((block[10] + 256 * block[11]) % p.alignment == 0);
            auto received = decoder.parse(block, p.tx);
            check(received.size() == n);
            for (unsigned k = 0; k < n; ++k) {
                check(std::ranges::equal(remaining[k], received[k]));
                check((received[k].data() - block.data() + 14) % p.divisor == p.remainder);
            }
            remaining = remaining.subspan(n);
        }
    }
}

int main() {
    descriptors();
    parameters();
    packets();
    batches();
    std::cout << checks << " protocol checks passed\n";
}
