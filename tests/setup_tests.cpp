#include "setup_policy.hpp"
#include <iostream>

using namespace easy;
int main() {
    const std::wstring root = L"USB\\VID_05AC&PID_1905";
    const std::wstring parent = root + L"\\EXAMPLE";
    std::array<Child, 2> pair{{
        {root + L"&MI_00\\A", parent, L"USBNCM", L"USBNCM.INF", 10},
        {root + L"&MI_01\\B", parent, L"", L"", 28}
    }};
    validate_pair(pair);
    auto rejected = [](std::array<Child, 2> test) {
        try { validate_pair(test); } catch (const std::runtime_error&) { return; }
        throw std::runtime_error("Unsafe pair accepted");
    };
    for (auto id : {L"&MI_02\\A", L"&MI_03\\A", L"&MI_001\\A", L"&MI_00\\", L"\\PARENT"}) {
        auto wrong = pair;
        wrong[0].id = root + id;
        rejected(wrong);
    }
    auto bad = pair;
    bad[1].parent += L"2";
    rejected(bad);
    bad = pair;
    bad[0].problem = 0;
    rejected(bad);
    bad = pair;
    bad[0].inf = L"OEM10.INF";
    rejected(bad);
    bad = pair;
    bad[0].id = L"USB\\VID_05AC&PID_1902&MI_00\\A";
    rejected(bad);
    for (auto& child : pair) {
        child.service = L"WINUSB";
        child.inf = L"WINUSB.INF";
        child.problem = 0;
    }
    validate_pair(pair);
    std::cout << "Setup device selection checks passed\n";
}
