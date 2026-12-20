#pragma once
// Self-update from Pebble's GitHub releases. Pebble asks GitHub for the latest release now and then;
// if it is newer, it downloads that release's Pebble.exe in the background, checks it against the
// SHA-256 GitHub publishes for it, and swaps it in beside the running copy. The new version starts
// the next time Pebble restarts (it restarts itself when you aren't using it).
#include <cstdint>
#include <string>
#include <vector>

namespace pebble {

constexpr wchar_t kUpdateRepo[] = L"ericwangAISavy/Pebble";
constexpr wchar_t kUpdateAsset[] = L"Pebble.exe";

// -1, 0 or 1 as a < b, a == b, a > b. Accepts "v1.2.3" or "1.2.3"; missing parts count as 0.
int CompareVersions(const std::wstring& a, const std::wstring& b);

struct ReleaseInfo {
  std::wstring version;   // "0.2.0" (tag without the v)
  std::wstring assetUrl;  // https download of Pebble.exe
  uint64_t size = 0;
  std::string sha256;     // lowercase hex, from GitHub's asset digest
};
// Reads GitHub's "latest release" response. False unless it names a published release with a
// Pebble.exe asset served from GitHub over https, with its size and SHA-256 digest.
bool ParseRelease(const std::wstring& json, ReleaseInfo& out);

std::string Sha256Hex(const std::vector<uint8_t>& data);
bool LooksLikeExe(const std::vector<uint8_t>& data);  // a Windows executable (PE) at all

enum class UpdateResult { UpToDate, Staged, Offline, BadRelease, BadDownload, CantWrite };
struct UpdateOutcome {
  UpdateResult result = UpdateResult::Offline;
  std::wstring version;  // the newer version, when there is one
  std::wstring staged;   // where the verified new exe was saved
};
// Blocking (call it on a worker): checks GitHub and, if there is a newer release, downloads and
// verifies it into %LOCALAPPDATA%\Pebble\update.
UpdateOutcome CheckAndStage(const std::wstring& currentVersion);

// Puts a staged exe in place of the running one (renaming the running copy to <exe>.old, which
// Windows allows). Rolls back on failure. The running process keeps running the old code.
bool InstallStaged(const std::wstring& staged, const std::wstring& exe, std::wstring* error = nullptr);
void RemoveOldCopy(const std::wstring& exe);  // the .old left by the last update, once it has exited

}  // namespace pebble
