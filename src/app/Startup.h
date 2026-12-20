#pragma once
// Start with Windows: a per-user Run entry pointing at this exe (no admin rights, no scheduled task).
#include <string>

namespace pebble {

struct StartupEntry {
  const wchar_t* key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";  // under HKEY_CURRENT_USER
  const wchar_t* value = L"Pebble";
};

// The command Windows runs at sign-in for this exe.
std::wstring StartupCommand(const std::wstring& exe);
// True when the entry exists and points at exe (an entry for an old copy elsewhere counts as off).
bool StartupEnabled(const std::wstring& exe, const StartupEntry& e = {});
bool SetStartup(bool on, const std::wstring& exe, const StartupEntry& e = {});
std::wstring ThisExe();

}  // namespace pebble
