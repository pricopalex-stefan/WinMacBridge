#pragma once

#include <array>
#include <stdexcept>
#include <string>

namespace easy {
// PnP IDs, services and INF names are normalized to uppercase at the API boundary.
struct Child {
    std::wstring id, parent, service, inf;
    unsigned problem{};
    bool operator==(const Child&) const = default;
};

inline int public_index(const std::wstring& id) {
    const std::wstring prefix = L"USB\\VID_05AC&PID_1905&MI_0";
    if (!id.starts_with(prefix) || id.size() <= prefix.size() + 2 ||
        id[prefix.size()+1] != L'\\' || id.find(L'\\', prefix.size()+2) != std::wstring::npos)
        return -1;
    auto digit = id[prefix.size()];
    return digit == L'0' || digit == L'1' ? digit - L'0' : -1;
}

inline void validate_pair(const std::array<Child, 2>& pair) {
    const auto& parent = pair[0].parent;
    if (!parent.starts_with(L"USB\\VID_05AC&PID_1905\\") || parent.back() == L'\\' ||
        parent != pair[1].parent || public_index(pair[0].id) != 0 || public_index(pair[1].id) != 1)
        throw std::runtime_error("Connect one Apple 05AC:1905 Mac using a USB data cable.");
    for (const auto& dev : pair) {
        const bool inbox = dev.service == L"WINUSB" && dev.inf == L"WINUSB.INF";
        const bool failed = dev.service == L"USBNCM" && dev.inf == L"USBNCM.INF" && dev.problem == 10;
        const bool missing = dev.service.empty() && dev.inf.empty() && dev.problem == 28;
        if (!inbox && !failed && !missing)
            throw std::runtime_error("Unexpected or working USB driver. Automatic changes stopped.");
    }
}
}
