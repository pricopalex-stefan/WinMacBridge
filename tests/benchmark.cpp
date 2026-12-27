#include "ncm.hpp"
#include <array>
#include <chrono>
#include <iostream>

int main() {
    using namespace ncm;
    constexpr unsigned loops = 200000;
    const Limits constraints{32764,32764,4,0,4,false,false};
    for (unsigned size : {64, 256, 1514}) {
        Buffer raw(size, 3), block;
        std::array<View, max_batch> input;
        input.fill(View(raw));
        Decoder decoder;
        for (unsigned count : {1u, 4u, max_batch}) {
            std::size_t bytes = 0;
            const auto start = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < loops / count; ++i) {
                unsigned n = encode_batch(block, std::span<const View>(input).first(count),
                                          constraints, 512, std::uint16_t(i));
                if (n != count) return 1;
                for (auto v : decoder.parse(block, constraints.rx)) bytes += v.size();
            }
            const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
            if (bytes != loops * size) return 1;
            std::cout << size << " bytes, " << count << " frames per NTB, " << loops / count
                      << " blocks, " << elapsed.count() * 1e9 / loops
                      << " ns per frame for in-memory encode + decode (no I/O)\n";
        }
    }
}
