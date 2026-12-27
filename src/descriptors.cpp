#include "ncm.hpp"

#include <iomanip>
#include <ostream>
#include <stdexcept>

namespace ncm {
Link inspect(View config, std::ostream* log) {
    if (config.size() < 9 || config[0] != 9 || config[1] != 2 ||
        config.size() != unsigned(config[2] + 256 * config[3]))
        throw std::invalid_argument("Invalid USB configuration length");
    Link result{}, candidate{};
    unsigned number = 256, expected = 0, actual = 0;
    bool control = false, idle = false;
    auto finish = [&] {
        if (actual != expected) throw std::invalid_argument("Endpoint count mismatch");
        if (number != 1 || !candidate.alt || !candidate.in || !candidate.out) return;
        if (result.alt) throw std::invalid_argument("Ambiguous data alternate");
        result.alt = candidate.alt;
        result.in = candidate.in;
        result.out = candidate.out;
        result.in_packet = candidate.in_packet;
        result.out_packet = candidate.out_packet;
    };
    for (std::size_t i = 9; i < config.size();) {
        unsigned n = config[i];
        if (n < 2 || n > config.size() - i) throw std::invalid_argument("Truncated descriptor");
        View d = config.subspan(i, n);
        i += n;
        if (d[1] == 4) {
            finish();
            if (n < 9) throw std::invalid_argument("Short interface");
            number = d[2];
            candidate = {};
            candidate.alt = d[3];
            expected = d[4];
            actual = 0;
            if (log) *log << "Interface " << number << " alt " << +d[3] << " class "
                          << +d[5] << "/" << +d[6] << "/" << +d[7] << " endpoints " << expected << '\n';
            if (number == 0) {
                if (control || d[3] || d[5] != 2 || d[6] != 13)
                    throw std::invalid_argument("MI_00 is not a single CDC-NCM control");
                control = true;
            }
            if (number == 1) {
                if (d[5] != 10 || d[6] || (d[7] != 1 && d[7] != 0))
                    throw std::invalid_argument("MI_01 is not NCM data");
                if (!d[3] && !expected) idle = true;
            }
        } else if (d[1] == 5) {
            if (n < 7 || ++actual > expected) throw std::invalid_argument("Unexpected endpoint");
            unsigned type = d[3] & 3, packet = (d[4] + 256 * d[5]) & 2047;
            bool in = (d[2] & 128) != 0;
            if (log) *log << "  EP 0x" << std::hex << +d[2] << std::dec
                          << " type " << type << " max packet " << packet << '\n';
            if (!number && in && type == 3) result.notifications = true;
            if (number == 1 && type == 2) {
                auto& ep = in ? candidate.in : candidate.out;
                if (ep || !(d[2] & 15) || (d[2] & 0x70) || !packet || packet > 1024)
                    throw std::invalid_argument("Invalid or duplicate bulk endpoint");
                ep = d[2];
                (in ? candidate.in_packet : candidate.out_packet) = packet;
            }
        } else if (d[1] == 0x24 && number == 0) {
            if (n < 3) throw std::invalid_argument("Short CDC descriptor");
            if (d[2] == 6 && (n != 5 || d[3] != 0 || d[4] != 1))
                throw std::invalid_argument("CDC union does not pair 00 with 01");
            if (d[2] == 0x1a && n >= 6) result.capabilities = d[5];
            if (d[2] == 0x0f && n >= 13) result.segment = d[8] + 256 * d[9];
        }
    }
    finish();
    if (!control || !idle || !result.alt) throw std::invalid_argument("Missing public control, idle or data alternate");
    if (log) *log << "Public pair 00/01, interrupt IN " << (result.notifications ? "present" : "absent")
                  << ", max segment " << result.segment << ", NCM capabilities " << +result.capabilities << '\n';
    if (result.segment && result.segment < max_frame) throw std::invalid_argument("USB Ethernet MTU below 1500");
    return result;
}
}
