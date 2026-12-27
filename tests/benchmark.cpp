#include "ncm.hpp"
#include <chrono>
#include <iostream>

int main() {
    using namespace ncm;
    constexpr int loops = 200000;
    const Limits constraints{32764,32764,4,0,4,false,false};
    for (unsigned size : {64, 256, 1514}) {
        Buffer raw(size, 3), block;
        std::size_t bytes = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < loops; ++i) {
            encode(block, raw, constraints, 512, std::uint16_t(i));
            bytes += decode(block, constraints.rx).front().size();
        }
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        if (bytes != loops * size) return 1;
        std::cout << size << " bytes: " << elapsed.count() * 1e9 / loops
                  << " ns per in-memory encode + decode (no I/O)\n";
    }
}
