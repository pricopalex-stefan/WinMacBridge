#include "ncm.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

using namespace ncm;

static unsigned checks;
static void check(bool result) {
    ++checks;
    if (!result) throw std::runtime_error("Check failed: " + std::to_string(checks));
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

int main() {
    descriptors();
    parameters();
    packets();
    std::cout << checks << " protocol checks passed\n";
}
