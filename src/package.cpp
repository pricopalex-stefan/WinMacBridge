#include "windows.hpp"
#include "easy.hpp"

#include <setupapi.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <winhttp.h>
#include <sddl.h>
#include <objbase.h>
#include <array>
#include <fstream>
#include <iostream>
#include <memory>

namespace easy {
namespace fs = std::filesystem;
namespace {
constexpr char archive_hash[] = "36e2609b7ceefedcb978ce5c48caf9e0e5af83423717c4e2e3c1d7ebca8f62a5";
constexpr char inf_hash[] = "1327ab3a8c50691f04bea8e2ca356c5b604092a719e219464f8cc4b42e192de9";
constexpr char cat_hash[] = "ee062e5ef2743ceab10c64830e4cefe52e35cc1ece85947ac4e61ddd1c0b05f7";
constexpr char sys_hash[] = "581dcaace05d5c1ac9512457ff50565aca5d904d2c209bd3fc369ca4d4a0d2b1";

void verify_hash(const fs::path& path, const char* expected) {
    auto length = fs::file_size(path);
    if (!length || length > 1024 * 1024) throw std::runtime_error("Unexpected TAP file size");
    ncm::Buffer bytes(static_cast<size_t>(length));
    std::ifstream input(path, std::ios::binary);
    input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(length));
    if (!input || input.peek() != EOF) throw std::runtime_error("Incomplete TAP file");
    BYTE hash[32]{};
    DWORD size = sizeof(hash);
    require(CryptHashCertificate2(L"SHA256", 0, nullptr, bytes.data(), DWORD(length), hash, &size),
            "Check TAP package hash");
    std::string hex;
    for (auto value : hash) {
        constexpr char digits[] = "0123456789abcdef";
        hex += digits[value >> 4];
        hex += digits[value & 15];
    }
    if (hex != expected) throw std::runtime_error("TAP checksum mismatch. No driver will be installed.");
}

void verify_catalog(const fs::path& file) {
    WINTRUST_FILE_INFO catalog{};
    catalog.cbStruct = sizeof(catalog);
    catalog.pcwszFilePath = file.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &catalog;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    LONG result = WinVerifyTrust(nullptr, &action, &data);
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &action, &data);
    if (result != ERROR_SUCCESS)
        throw std::runtime_error("Windows did not trust the TAP catalog. Setup stopped.");
}

struct Workspace {
    fs::path path;
    explicit Workspace(bool elevated) {
        GUID id{};
        wchar_t name[48]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, 48))
            throw std::runtime_error("Could not allocate a unique staging directory");
        if (elevated) {
            wchar_t base[MAX_PATH]{};
            const auto count = GetWindowsDirectoryW(base, MAX_PATH);
            if (!count || count >= MAX_PATH) throw std::runtime_error("Invalid Windows directory");
            path = fs::path(base) / L"Temp" / name;
            PSECURITY_DESCRIPTOR descriptor{};
            require(ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)", SDDL_REVISION_1, &descriptor, nullptr),
                "Create private staging permissions");
            SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
            BOOL created = CreateDirectoryW(path.c_str(), &security);
            auto error = GetLastError();
            LocalFree(descriptor);
            if (!created) throw std::system_error(int(error), std::system_category(), "Create staging folder");
        } else {
            path = fs::temp_directory_path() / name;
            require(CreateDirectoryW(path.c_str(), nullptr), "Create check folder");
        }
    }
    ~Workspace() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
Internet checked(HINTERNET handle) {
    require(handle != nullptr, "Open HTTPS connection to GitHub");
    return Internet(handle, WinHttpCloseHandle);
}

void download(const fs::path& target) {
    const auto session = checked(WinHttpOpen(L"WinMacBridge", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    require(WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 15000), "Set download timeout");
    const auto connection = checked(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
    const auto request = checked(WinHttpOpenRequest(connection.get(), L"GET",
        L"/OpenVPN/tap-windows6/releases/download/9.27.0/dist.win10.zip", nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
    require(WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) &&
            WinHttpReceiveResponse(request.get(), nullptr), "Download the OpenVPN TAP driver");
    DWORD status{}, size = sizeof(status);
    require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                nullptr, &status, &size, nullptr), "HTTP status");
    if (status != 200) throw std::runtime_error("OpenVPN download failed. HTTP " + std::to_string(status));
    std::ofstream out(target, std::ios::binary);
    std::array<char, 16384> block{};
    for (DWORD total = 0;;) {
        DWORD n{};
        require(WinHttpReadData(request.get(), block.data(), DWORD(block.size()), &n), "Read TAP package");
        if (!n) break;
        total += n;
        if (total > 1024 * 1024 || !out.write(block.data(), n))
            throw std::runtime_error("Unexpected TAP download size or disk error");
    }
}

fs::path system_directory() {
    wchar_t system[MAX_PATH]{};
    UINT n = GetSystemDirectoryW(system, MAX_PATH);
    if (!n || n >= MAX_PATH) throw std::runtime_error("Windows system directory unavailable");
    return system;
}

void extract(const fs::path& folder) {
    const auto tar = system_directory() / L"tar.exe";
    std::wstring args = L"tar.exe -xf tap.zip dist.win10/amd64/OemVista.inf "
                        L"dist.win10/amd64/tap0901.cat dist.win10/amd64/tap0901.sys";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    require(CreateProcessW(tar.c_str(), args.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, folder.c_str(), &startup, &process), "Extract TAP with Windows tar");
    Handle child(process.hProcess), thread(process.hThread);
    DWORD code{};
    if (WaitForSingleObject(child, 30000) != WAIT_OBJECT_0 ||
        !GetExitCodeProcess(child, &code) || code != 0)
        throw std::runtime_error("Could not extract TAP files");
}
} // namespace

fs::path executable() {
    wchar_t path[32768]{};
    DWORD count = GetModuleFileNameW(nullptr, path, 32768);
    if (!count || count >= 32768) throw std::runtime_error("Cannot locate WinMacBridge");
    return path;
}

std::wstring prepare_tap_package(bool stage) {
    Workspace scratch(stage);
    const auto archive = scratch.path / L"tap.zip";
    const auto offline = executable().parent_path() / L"dist.win10.zip";
    if (fs::exists(offline)) {
        if (fs::file_size(offline) > 1024 * 1024) throw std::runtime_error("Unexpected offline package size");
        fs::copy_file(offline, archive);
    } else {
        std::cout << "Downloading TAP-Windows 9.27.0 from OpenVPN on GitHub...\n";
        download(archive);
    }
    verify_hash(archive, archive_hash);
    extract(scratch.path);
    auto dir = scratch.path / L"dist.win10" / L"amd64";
    auto inf = dir / L"OemVista.inf";
    verify_hash(inf, inf_hash);
    verify_hash(dir / L"tap0901.sys", sys_hash);
    verify_hash(dir / L"tap0901.cat", cat_hash);
    verify_catalog(dir / L"tap0901.cat");
    std::cout << "TAP package hashes and Windows catalog trust verified.\n";
    if (!stage) return {};
    // TAP instances share a kernel service. Never replace a different binary.
    const auto current = system_directory() / L"drivers" / L"tap0901.sys";
    if (fs::exists(current)) {
        try { verify_hash(current, sys_hash); }
        catch (const std::exception&) {
            throw std::runtime_error("An existing TAP driver differs. Leaving it unchanged. Use manual setup.");
        }
    }
    wchar_t installed[MAX_PATH]{};
    require(SetupCopyOEMInfW(inf.c_str(), nullptr, SPOST_PATH, 0, installed, MAX_PATH, nullptr, nullptr),
            "Stage signed TAP driver");
    verify_hash(installed, inf_hash);
    return installed;
}
}
