#include "windows.hpp"
#include "easy.hpp"
#include "setup_policy.hpp"

#include <cfgmgr32.h>
#include <setupapi.h>
#include <newdev.h>
#include <shellapi.h>
#include <algorithm>
#include <cstring>
#include <cwctype>
#include <iostream>
#include <memory>
#include <regex>

namespace easy {
namespace {
using std::wstring;
constexpr wchar_t state_path[] = L"SOFTWARE\\WinMacBridge\\Setup";
constexpr wchar_t registration[] = L"{1867A0D2-F9B0-490A-B838-A5259C03C73E}\0";
constexpr wchar_t tap_hardware[] = L"root\\tap0901\0";
constexpr GUID network_class{0x4d36e972,0xe325,0x11ce,{0xbf,0xc1,0x08,0x00,0x2b,0xe1,0x03,0x18}};
using DeviceSet = std::unique_ptr<void, decltype(&SetupDiDestroyDeviceInfoList)>;
using Key = std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)>;

void check(LSTATUS error, const char* action) {
    if (error != ERROR_SUCCESS) throw std::system_error(int(error), std::system_category(), action);
}

wstring upper(wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return wchar_t(towupper(c)); });
    return value;
}

Key state(bool write) {
    HKEY key{};
    auto rc = write ? RegCreateKeyExW(HKEY_LOCAL_MACHINE, state_path, 0, nullptr, 0,
                                      KEY_READ | KEY_WRITE, nullptr, &key, nullptr)
                    : RegOpenKeyExW(HKEY_LOCAL_MACHINE, state_path, 0, KEY_READ, &key);
    if (write || rc != ERROR_FILE_NOT_FOUND) check(rc, "Open setup state");
    return {key, RegCloseKey};
}

wstring value(HKEY key, const wchar_t* name) {
    if (!key) return {};
    wchar_t result[1024]{};
    DWORD length = sizeof(result);
    auto rc = RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, result, &length);
    if (rc == ERROR_FILE_NOT_FOUND) return {};
    check(rc, "Read setup value");
    return result;
}

void save(HKEY key, const wchar_t* name, const wstring& text) {
    check(RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()),
                         DWORD((text.size()+1)*sizeof(wchar_t))), "Save setup state");
}

DeviceSet list(HDEVINFO raw) {
    require(raw != INVALID_HANDLE_VALUE, "Enumerate Windows devices");
    return {raw, SetupDiDestroyDeviceInfoList};
}

SP_DEVINFO_DATA open_node(HDEVINFO set, const wstring& id, DWORD flags = 0) {
    SP_DEVINFO_DATA d{};
    d.cbSize = sizeof(d);
    require(SetupDiOpenDeviceInfoW(set, id.c_str(), nullptr, flags, &d), "Reopen selected device");
    return d;
}

wstring instance(DEVINST dev) {
    wchar_t id[MAX_DEVICE_ID_LEN]{};
    if (CM_Get_Device_IDW(dev, id, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
        throw std::runtime_error("Cannot identify connected device");
    return upper(id);
}

wstring property(DEVINST dev, ULONG type) {
    wchar_t text[1024]{};
    ULONG bytes = sizeof(text);
    auto rc = CM_Get_DevNode_Registry_PropertyW(dev, type, nullptr, text, &bytes, 0);
    if (rc == CR_NO_SUCH_VALUE) return {};
    if (rc != CR_SUCCESS || bytes >= sizeof(text)) throw std::runtime_error("Cannot read device property");
    return upper(text);
}

Key device_key(HDEVINFO set, SP_DEVINFO_DATA& dev, DWORD type, bool write = false) {
    HKEY k = SetupDiOpenDevRegKey(set, &dev, DICS_FLAG_GLOBAL, 0, type,
                                 KEY_QUERY_VALUE | (write ? KEY_SET_VALUE : 0));
    require(k != INVALID_HANDLE_VALUE, "Open device properties");
    return {k, RegCloseKey};
}

std::array<Child, 2> connected() {
    auto set = list(SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT));
    std::array<Child, 2> found{};
    SP_DEVINFO_DATA data{};
    data.cbSize = sizeof(data);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set.get(), i, &data); ++i) {
        auto id = instance(data.DevInst);
        int n = public_index(id);
        if (n < 0) continue;
        DEVINST parent{};
        ULONG status{}, problem{};
        if (!found[n].id.empty() || CM_Get_Parent(&parent, data.DevInst, 0) != CR_SUCCESS ||
            property(parent, CM_DRP_SERVICE) != L"USBCCGP" ||
            CM_Get_DevNode_Status(&status, &problem, data.DevInst, 0) != CR_SUCCESS)
            throw std::runtime_error("Expected one Mac with the Microsoft composite parent.");
        auto service = property(data.DevInst, CM_DRP_SERVICE);
        wstring inf;
        if (!service.empty()) inf = upper(value(device_key(set.get(), data, DIREG_DRV).get(), L"InfPath"));
        found[n] = {id, instance(parent), service, inf, unsigned(problem)};
    }
    validate_pair(found);
    return found;
}

wstring windows_inf(const wchar_t* name) {
    wchar_t path[MAX_PATH]{};
    auto n = GetWindowsDirectoryW(path, MAX_PATH);
    if (!n || n >= MAX_PATH) throw std::runtime_error("Cannot locate Windows INF directory");
    return wstring(path) + L"\\INF\\" + name;
}

// Restrict enumeration to one system INF. Use the global class list for
// the inbox WinUSB choice, even when the previous class was Net.
SP_DRVINFO_DATA_W select_driver(HDEVINFO set, SP_DEVINFO_DATA* dev, const wstring& inf) {
    SP_DEVINSTALL_PARAMS_W params{};
    params.cbSize = sizeof(params);
    require(SetupDiGetDeviceInstallParamsW(set, dev, &params), "Read driver selection options");
    params.Flags |= DI_ENUMSINGLEINF;
    params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
    if (inf.size() >= MAX_PATH) throw std::runtime_error("Driver path is too long");
    std::copy_n(inf.c_str(), inf.size()+1, params.DriverPath);
    require(SetupDiSetDeviceInstallParamsW(set, dev, &params), "Select system INF");
    const DWORD type = dev ? SPDIT_COMPATDRIVER : SPDIT_CLASSDRIVER;
    require(SetupDiBuildDriverInfoList(set, dev, type), "Read signed driver choices");
    SP_DRVINFO_DATA_W driver{};
    driver.cbSize = sizeof(driver);
    for (DWORD i = 0; SetupDiEnumDriverInfoW(set, dev, type, i, &driver); ++i) {
        DWORD bytes{};
        SetupDiGetDriverInfoDetailW(set, dev, &driver, nullptr, 0, &bytes);
        if (bytes < sizeof(SP_DRVINFO_DETAIL_DATA_W)) continue;
        ncm::Buffer buffer(bytes);
        auto detail = reinterpret_cast<SP_DRVINFO_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(*detail);
        require(SetupDiGetDriverInfoDetailW(set, dev, &driver, detail, bytes, nullptr), "Check driver model");
        if (upper(detail->InfFileName) != upper(inf)) continue;
        if (!dev && (upper(detail->SectionName) != L"WINUSB" ||
                     upper(detail->HardwareID) != L"USB\\MS_COMP_WINUSB" ||
                     upper(driver.ProviderName) != L"MICROSOFT")) continue;
        return driver;
    }
    throw std::runtime_error("No matching signed driver choice. See the manual setup guide.");
}

DeviceSet winusb_list() {
    // Both unclassified and Net children must be able to join this set.
    // Inherit the signed class driver list when opening a specific child.
    auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
    auto driver = select_driver(set.get(), nullptr, windows_inf(L"winusb.inf"));
    require(SetupDiSetSelectedDriverW(set.get(), nullptr, &driver), "Select Microsoft WinUSB");
    return set;
}

bool registered(HKEY key) {
    DWORD type{}, bytes{};
    auto rc = RegQueryValueExW(key, L"DeviceInterfaceGUID", nullptr, nullptr, nullptr, &bytes);
    if (rc != ERROR_FILE_NOT_FOUND) throw std::runtime_error("Existing single GUID. No changes allowed.");
    wchar_t existing[64]{};
    bytes = sizeof(existing);
    rc = RegQueryValueExW(key, L"DeviceInterfaceGUIDs", nullptr, &type,
                          reinterpret_cast<BYTE*>(existing), &bytes);
    if (rc == ERROR_FILE_NOT_FOUND) return false;
    if (rc != ERROR_SUCCESS || type != REG_MULTI_SZ || bytes != sizeof(registration) ||
        std::memcmp(existing, registration, sizeof(registration)) != 0)
        throw std::runtime_error("Another USB registration exists. It will be left intact.");
    return true;
}

bool child_registered(const Child& child) {
    auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
    auto d = open_node(set.get(), child.id);
    auto raw = SetupDiOpenDevRegKey(set.get(), &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_QUERY_VALUE);
    if (raw == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        if (error == ERROR_KEY_DOES_NOT_EXIST || error == ERROR_FILE_NOT_FOUND) return false;
        throw std::system_error(int(error), std::system_category(), "Check USB registration");
    }
    Key key(raw, RegCloseKey);
    return registered(key.get());
}

void restart(HDEVINFO set, SP_DEVINFO_DATA& d) {
    SP_PROPCHANGE_PARAMS p{};
    p.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
    p.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
    p.StateChange = DICS_PROPCHANGE;
    p.Scope = DICS_FLAG_CONFIGSPECIFIC;
    if (!SetupDiSetClassInstallParamsW(set, &d, &p.ClassInstallHeader, sizeof(p)) ||
        !SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, set, &d))
        std::cout << "Reconnect the USB cable to the same ports after setup.\n";
}

void bind(const Child& child) {
    if (child.service != L"WINUSB") {
        auto set = winusb_list();
        auto d = open_node(set.get(), child.id, DIOD_INHERIT_CLASSDRVS);
        SP_DRVINFO_DATA_W driver{};
        driver.cbSize = sizeof(driver);
        require(SetupDiGetSelectedDriverW(set.get(), &d, &driver), "Confirm WinUSB choice for USB child");
        BOOL reboot{};
        require(DiInstallDevice(nullptr, set.get(), &d, &driver, 0, &reboot), "Select inbox WinUSB");
        if (reboot) throw std::runtime_error("Windows requested a restart. Restart and reopen WinMacBridge.");
    }
    auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
    auto d = open_node(set.get(), child.id);
    if (property(d.DevInst, CM_DRP_SERVICE) != L"WINUSB")
        throw std::runtime_error("WinUSB did not start. Reconnect and reopen WinMacBridge.");
    auto key = device_key(set.get(), d, DIREG_DEV, true);
    if (!registered(key.get())) {
        check(RegSetValueExW(key.get(), L"DeviceInterfaceGUIDs", 0, REG_MULTI_SZ,
                             reinterpret_cast<const BYTE*>(registration), sizeof(registration)), "Register interface");
        key.reset();
        restart(set.get(), d);
    }
}

void restore_child(const Child& child, const wstring& original) {
    if (child.service != L"WINUSB" || original == L"REGISTERED") return;
    if (original != L"WINUSB" && original != L"USBNCM" && original != L"UNBOUND")
        throw std::runtime_error("Missing or invalid device snapshot");
    auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
    auto d = open_node(set.get(), child.id);
    auto key = device_key(set.get(), d, DIREG_DEV, true);
    if (registered(key.get())) check(RegDeleteValueW(key.get(), L"DeviceInterfaceGUIDs"), "Undo registration");
    key.reset();
    BOOL reboot{};
    if (original == L"WINUSB") restart(set.get(), d);
    else if (original == L"UNBOUND")
        require(DiInstallDevice(nullptr, set.get(), &d, nullptr, DIIDFLAG_INSTALLNULLDRIVER, &reboot),
                "Restore originally unbound child");
    else {
        auto driver = select_driver(set.get(), &d, windows_inf(L"usbncm.inf"));
        require(DiInstallDevice(nullptr, set.get(), &d, &driver, 0, &reboot), "Restore UsbNcm");
    }
    if (reboot) std::cout << "Windows requested a restart.\n";
}

void install_tap(HKEY record, const wstring& inf) {
    auto set = list(SetupDiCreateDeviceInfoList(&network_class, nullptr));
    SP_DEVINFO_DATA d{};
    d.cbSize = sizeof(d);
    require(SetupDiCreateDeviceInfoW(set.get(), L"Net", &network_class, L"WinMacBridge TAP",
                                    nullptr, DICD_GENERATE_ID, &d), "Create dedicated TAP");
    require(SetupDiSetDeviceRegistryPropertyW(set.get(), &d, SPDRP_HARDWAREID,
            reinterpret_cast<const BYTE*>(tap_hardware), sizeof(tap_hardware)), "Select TAP hardware");
    require(SetupDiCallClassInstaller(DIF_REGISTERDEVICE, set.get(), &d), "Register dedicated TAP");
    BOOL reboot{};
    try {
        auto driver = select_driver(set.get(), &d, inf);
        require(DiInstallDevice(nullptr, set.get(), &d, &driver, 0, &reboot), "Install dedicated TAP");
        save(record, L"TapId", instance(d.DevInst));
    } catch (...) {
        DiUninstallDevice(nullptr, set.get(), &d, 0, &reboot);
        throw;
    }
    if (reboot) throw std::runtime_error("Restart Windows, then double-click WinMacBridge again.");
}

wstring tap_id(HKEY record) {
    const auto id = value(record, L"TapId");
    if (id.empty()) return {};
    if (!id.starts_with(L"ROOT\\NET\\")) throw std::runtime_error("Unexpected saved adapter identity.");
    auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
    auto d = open_node(set.get(), id);
    if (property(d.DevInst, CM_DRP_HARDWAREID) != L"ROOT\\TAP0901" ||
        property(d.DevInst, CM_DRP_SERVICE) != L"TAP0901")
        throw std::runtime_error("Saved adapter no longer matches TAP-Windows.");
    auto key = device_key(set.get(), d, DIREG_DRV);
    auto guid = value(key.get(), L"NetCfgInstanceId");
    if (!std::regex_match(guid, std::wregex(LR"(\{[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\})")))
        throw std::runtime_error("Windows is still preparing the TAP adapter. Reopen WinMacBridge.");
    auto previous = value(record, L"TapGuid");
    if (!previous.empty() && upper(previous) != upper(guid)) throw std::runtime_error("TAP identity changed.");
    return guid;
}
} // namespace

void check_inbox_driver() {
    winusb_list();
    std::cout << "Found Microsoft WinUSB in the local Windows driver list.\n";
}

std::string dedicated_tap() {
    auto key = state(false);
    if (!key) return {};
    auto guid = tap_id(key.get());
    std::string ascii;
    for (wchar_t c : guid) ascii.push_back(static_cast<char>(c));
    return ascii;
}

bool ready() {
    const auto pair = connected();
    auto key = state(false);
    if (!key) return false;
    if (value(key.get(), L"ParentId") != pair[0].parent ||
        value(key.get(), L"ControlId") != pair[0].id || value(key.get(), L"DataId") != pair[1].id)
        throw std::runtime_error("Use the original USB ports. Another setup is already recorded.");
    return pair[0].service == L"WINUSB" && pair[1].service == L"WINUSB" &&
        child_registered(pair[0]) && child_registered(pair[1]) && !dedicated_tap().empty();
}

void configure(bool undo) {
    auto pair = connected();
    auto old = state(false);
    if (undo && !old) throw std::runtime_error("No automatic setup to undo.");
    if (old && (value(old.get(), L"ParentId") != pair[0].parent ||
        value(old.get(), L"ControlId") != pair[0].id || value(old.get(), L"DataId") != pair[1].id))
        throw std::runtime_error("Reconnect the original Mac on the same USB ports.");
    if (!undo) check_inbox_driver();
    if (old) tap_id(old.get());

    constexpr const wchar_t* labels[]{L"Control", L"Data"};
    wstring original[2];
    for (int i = 0; i < 2; ++i) {
        auto& c = pair[i];
        original[i] = old ? value(old.get(), labels[i]) :
            (c.service.empty() ? L"UNBOUND" : c.service);
        if (child_registered(c) && !old) {
            if (c.service != L"WINUSB") throw std::runtime_error("Pre-existing USB registration. Setup stopped.");
            original[i] = L"REGISTERED";
        }
        if (original[i].empty()) throw std::runtime_error("Setup snapshot incomplete. Check saved state.");
    }
    const wstring prompt = undo
        ? L"Restore the saved USB child drivers and remove only the dedicated TAP adapter? "
          L"The signed driver package will stay in the Windows driver store."
        : L"Save the current driver state, bind Microsoft WinUSB to the two public USB interfaces, "
          L"and register them for WinMacBridge?\n\n"
          L"Setup will use OpenVPN TAP-Windows 9.27.0 from the local ZIP or GitHub and install a "
          L"dedicated signed Ethernet adapter if needed. DHCP may change the default route. "
          L"Private interfaces and the composite parent are left alone.";
    if (MessageBoxW(nullptr, (prompt + L"\n\n" + pair[0].id + L"\n" + pair[1].id).c_str(),
                    L"WinMacBridge | Confirm changes", MB_YESNO | MB_ICONQUESTION |
                    MB_DEFBUTTON2 | MB_SETFOREGROUND) != IDYES)
        throw std::runtime_error("Cancelled. No changes made.");
    auto check_pair = [&]() {
        if (connected() != pair) throw std::runtime_error("USB device changed during setup. Reopen WinMacBridge.");
    };
    check_pair();
    if (undo) {
        restore_child(pair[1], original[1]);
        restore_child(pair[0], original[0]);
        if (!tap_id(old.get()).empty()) {
            auto set = list(SetupDiCreateDeviceInfoList(nullptr, nullptr));
            auto d = open_node(set.get(), value(old.get(), L"TapId"));
            BOOL reboot{};
            require(DiUninstallDevice(nullptr, set.get(), &d, 0, &reboot), "Remove dedicated TAP");
            if (reboot) std::cout << "Windows requested a restart.\n";
        }
        old.reset();
        check(RegDeleteKeyW(HKEY_LOCAL_MACHINE, state_path), "Remove setup state");
        return;
    }
    bool create = value(old.get(), L"TapId").empty();
    wstring inf;
    if (create) inf = prepare_tap_package(true);
    check_pair();
    auto record = state(true);
    if (!old) {
        save(record.get(), L"ControlId", pair[0].id);
        save(record.get(), L"DataId", pair[1].id);
        save(record.get(), L"ParentId", pair[0].parent);
        for (int i = 0; i < 2; ++i) {
            save(record.get(), labels[i], original[i]);
            save(record.get(), (wstring(labels[i])+L"Inf").c_str(), pair[i].inf);
            save(record.get(), (wstring(labels[i])+L"Problem").c_str(), std::to_wstring(pair[i].problem));
        }
    }
    for (const auto& dev : pair) bind(dev);
    if (create) install_tap(record.get(), inf);
    save(record.get(), L"TapGuid", tap_id(record.get()));
}

void elevate(bool undo) {
    auto app = executable();
    auto folder = app.parent_path();
    SHELLEXECUTEINFOW call{};
    call.cbSize = sizeof(call);
    call.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    call.lpVerb = L"runas";
    call.lpFile = app.c_str();
    call.lpDirectory = folder.c_str();
    call.lpParameters = undo ? L"--admin-undo" : L"--admin-setup";
    call.nShow = SW_SHOWNORMAL;
    require(ShellExecuteExW(&call), "Windows administrator approval");
    Handle child(call.hProcess);
    DWORD code{};
    if (WaitForSingleObject(child, INFINITE) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child, &code) || code)
        throw std::runtime_error("Setup did not finish. See the setup message above.");
}
}
