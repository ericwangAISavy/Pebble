#include "Startup.h"

#include <windows.h>

namespace pebble {

std::wstring StartupCommand(const std::wstring& exe) { return L"\"" + exe + L"\""; }

std::wstring ThisExe() {
  wchar_t buf[MAX_PATH * 2];
  const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
  return n ? std::wstring(buf, n) : std::wstring();
}

bool StartupEnabled(const std::wstring& exe, const StartupEntry& e) {
  wchar_t buf[MAX_PATH * 2 + 8] = {};
  DWORD size = sizeof(buf) - sizeof(wchar_t);
  if (RegGetValueW(HKEY_CURRENT_USER, e.key, e.value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
    return false;
  return CompareStringOrdinal(buf, -1, StartupCommand(exe).c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool SetStartup(bool on, const std::wstring& exe, const StartupEntry& e) {
  HKEY k = nullptr;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, e.key, 0, nullptr, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, nullptr, &k,
                      nullptr) != ERROR_SUCCESS)
    return false;
  LSTATUS r;
  if (on) {
    const std::wstring cmd = StartupCommand(exe);
    r = RegSetValueExW(k, e.value, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
  } else {
    r = RegDeleteValueW(k, e.value);
    if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
  }
  RegCloseKey(k);
  return r == ERROR_SUCCESS && StartupEnabled(exe, e) == on;
}

}  // namespace pebble
