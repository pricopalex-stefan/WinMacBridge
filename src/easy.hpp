#pragma once

#include <filesystem>
#include <string>

namespace easy {
// Called by the interactive launcher. Only the elevated setup command
// writes device state, and only after a separate confirmation.
std::filesystem::path executable();
std::wstring prepare_tap_package(bool stage);
void check_inbox_driver();
void configure(bool undo);
std::string dedicated_tap();
bool ready();
void elevate(bool undo);
}
