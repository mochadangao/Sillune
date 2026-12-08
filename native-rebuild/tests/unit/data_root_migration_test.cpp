#include "platform/windows/local_settings_file_store.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;
using sillune::platform::windows::ApplyPendingDataMove;
using sillune::platform::windows::GetUserDataRootPath;
using sillune::platform::windows::PendingDataDirectory;
using sillune::platform::windows::ResetDataRootCacheForTests;
using sillune::platform::windows::SetDataDirectoryChoice;

void Expect(bool value, const char* message) {
    if (!value) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}

void WriteFile(const fs::path& path, const std::string& value) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output << value;
}

void WriteRegistry(const wchar_t* key, const wchar_t* name, const std::wstring& value) {
    HKEY handle = nullptr;
    Expect(RegCreateKeyExW(HKEY_CURRENT_USER, key, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &handle, nullptr) == ERROR_SUCCESS,
           "create a test registry key");
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    Expect(RegSetValueExW(handle, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes) == ERROR_SUCCESS,
           "write a test registry value");
    RegCloseKey(handle);
}

void DeleteRegistryValue(const wchar_t* key, const wchar_t* name) {
    HKEY handle = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_SET_VALUE, &handle) != ERROR_SUCCESS) return;
    RegDeleteValueW(handle, name);
    RegCloseKey(handle);
}

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        (L"sillune-data-root-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    // Keep the developer's real HKCU settings out of this test: every registry
    // read and write below is redirected into a temporary key.
    const std::wstring isolatedKey = L"Software\\SilluneDataRootTest-" + std::to_wstring(GetCurrentProcessId());
    HKEY isolated = nullptr;
    Expect(RegCreateKeyExW(HKEY_CURRENT_USER, isolatedKey.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                           nullptr, &isolated, nullptr) == ERROR_SUCCESS, "create the isolated registry root");
    Expect(RegOverridePredefKey(HKEY_CURRENT_USER, isolated) == ERROR_SUCCESS, "redirect HKCU for the test");

    wchar_t previousLocalAppData[32768]{};
    const DWORD previousLength = GetEnvironmentVariableW(L"LOCALAPPDATA", previousLocalAppData,
                                                         static_cast<DWORD>(std::size(previousLocalAppData)));
    const auto useLocalAppData = [](const fs::path& folder) {
        SetEnvironmentVariableW(L"LOCALAPPDATA", folder.c_str());
        ResetDataRootCacheForTests();
    };

    // A Lume installation is renamed into the Sillune folder on first launch.
    const auto appData = root / "appdata";
    WriteFile(appData / "Lume" / "application-settings.json", "{\"version\":1}");
    WriteFile(appData / "Lume" / "account" / "account.json", "account");
    useLocalAppData(appData);
    Expect(GetUserDataRootPath() == (appData / "Sillune").u8string(),
           "Lume data moves to the Sillune default root");
    Expect(fs::exists(appData / "Sillune" / "account" / "account.json"),
           "account data survives the move");
    Expect(!fs::exists(appData / "Lume" / "application-settings.json"),
           "the old Lume folder no longer holds the data");

    // A Sillune folder that only holds the WebView2 cache is merged with, not
    // replaced by, the Lume data.
    const auto merged = root / "merged";
    WriteFile(merged / "Lume" / "todo-data" / "todos.json", "todos");
    WriteFile(merged / "Lume" / "ui-preferences.json", "{\"clock\":{}}");
    WriteFile(merged / "Sillune" / "WebView2" / "EBWebView" / "cache.bin", "cache");
    useLocalAppData(merged);
    Expect(GetUserDataRootPath() == (merged / "Sillune").u8string(),
           "existing Sillune profile does not block the data migration");
    Expect(fs::exists(merged / "Sillune" / "todo-data" / "todos.json") &&
           fs::exists(merged / "Sillune" / "ui-preferences.json"),
           "data is merged beside the existing Sillune WebView2 profile");
    Expect(fs::exists(merged / "Sillune" / "WebView2" / "EBWebView" / "cache.bin"),
           "existing Sillune files are left untouched");

    // Old Lume recorded its own default folder in the legacy key. That value is
    // not a custom choice and must follow the new default.
    const auto legacyChosen = root / "legacy-chosen";
    WriteFile(legacyChosen / "Lume" / "application-settings.json", "{\"version\":1}");
    WriteRegistry(L"Software\\Lume", L"DataDirectory", (legacyChosen / "Lume").wstring());
    useLocalAppData(legacyChosen);
    Expect(GetUserDataRootPath() == (legacyChosen / "Sillune").u8string(),
           "the legacy default folder recorded in the registry still migrates");

    // An explicit custom folder chosen under Lume stays authoritative.
    const auto custom = root / "custom";
    const auto customData = root / "custom-data";
    WriteFile(customData / "Lume" / "application-settings.json", "{\"version\":1}");
    WriteRegistry(L"Software\\Lume", L"DataDirectory", custom.wstring());
    useLocalAppData(customData);
    Expect(GetUserDataRootPath() == custom.u8string(),
           "an explicit legacy data folder is still honoured");
    Expect(fs::exists(customData / "Lume" / "application-settings.json"),
           "honouring a custom folder does not move anything");
    DeleteRegistryValue(L"Software\\Lume", L"DataDirectory");

    // A migration interrupted after part of the data had already landed: the
    // marker keeps the Lume folder in use and the next launch finishes the move.
    const auto interrupted = root / "interrupted";
    WriteFile(interrupted / "Lume" / "account" / "account.json", "account");
    WriteFile(interrupted / "Sillune" / "application-settings.json", "{\"version\":1}");
    WriteRegistry(L"Software\\Sillune", L"LegacyMigrationPending", L"1");
    useLocalAppData(interrupted);
    Expect(GetUserDataRootPath() == (interrupted / "Sillune").u8string(),
           "a pending migration retries after a partial move");
    Expect(fs::exists(interrupted / "Sillune" / "account" / "account.json"),
           "data missing from the earlier partial copy is moved on retry");
    wchar_t marker[8]{};
    DWORD markerSize = static_cast<DWORD>(sizeof(marker));
    Expect(RegGetValueW(HKEY_CURRENT_USER, L"Software\\Sillune", L"LegacyMigrationPending",
                        RRF_RT_REG_SZ, nullptr, marker, &markerSize) != ERROR_SUCCESS,
           "the migration marker is cleared once everything is covered");

    // Both folders already hold data and no migration is pending: the Sillune
    // folder is in active use and stale Lume data must not be resurrected.
    const auto both = root / "both";
    WriteFile(both / "Lume" / "account" / "account.json", "old");
    WriteFile(both / "Sillune" / "application-settings.json", "{\"version\":1}");
    useLocalAppData(both);
    Expect(GetUserDataRootPath() == (both / "Sillune").u8string(),
           "an active Sillune root is not replaced by stale Lume data");
    Expect(!fs::exists(both / "Sillune" / "account"),
           "stale Lume data is not merged into an active Sillune root");

    // A folder chosen in Settings is applied on the next launch, and the rest of
    // that launch must already use the new location.
    const auto moveSource = root / "move-source";
    WriteFile(moveSource / "Lume" / "application-settings.json", "{\"version\":1}");
    WriteFile(moveSource / "Lume" / "todo-data" / "todos.json", "todos");
    useLocalAppData(moveSource);
    Expect(GetUserDataRootPath() == (moveSource / "Sillune").u8string(),
           "prepare the migrated root before a Settings move");
    const auto chosen = root / "chosen";
    Expect(SetDataDirectoryChoice(chosen.u8string()), "store a chosen data folder");
    Expect(PendingDataDirectory() == chosen.u8string(), "the choice is pending until the next launch");
    ResetDataRootCacheForTests();
    std::string error = "stale";
    Expect(ApplyPendingDataMove(error) && error.empty(), "the pending move succeeds");
    Expect(GetUserDataRootPath() == chosen.u8string(),
           "the rest of the launch uses the chosen folder, not the cached old one");
    Expect(fs::exists(chosen / "todo-data" / "todos.json"), "the whole data root moved");

    // A target that already holds data is refused: switching would abandon one
    // of the two folders.
    const auto occupied = root / "occupied";
    WriteFile(occupied / "application-settings.json", "{\"version\":1}");
    Expect(SetDataDirectoryChoice(occupied.u8string()), "store an occupied target");
    ResetDataRootCacheForTests();
    error.clear();
    Expect(!ApplyPendingDataMove(error) && error == "data-move-target-not-empty",
           "a target that already holds data is refused");
    Expect(GetUserDataRootPath() == chosen.u8string(), "the current data folder stays in use");
    Expect(PendingDataDirectory().empty(), "a permanently invalid choice is discarded");

    // A folder inside the current data root cannot be the new root.
    Expect(SetDataDirectoryChoice((chosen / "nested").u8string()), "store a nested target");
    ResetDataRootCacheForTests();
    error.clear();
    Expect(!ApplyPendingDataMove(error) && error == "data-move-invalid",
           "a nested target is refused");

    // Picking the folder already in use is a no-op.
    Expect(SetDataDirectoryChoice(chosen.u8string()), "store the current folder");
    ResetDataRootCacheForTests();
    error.clear();
    Expect(ApplyPendingDataMove(error) && error.empty(), "picking the current folder succeeds");
    Expect(GetUserDataRootPath() == chosen.u8string(), "the current folder is unchanged");

    // A Settings move that arrives while an upgrade was interrupted must start
    // from a completed upgrade, or the entries already in Sillune would be left
    // behind.
    const auto interruptedMove = root / "interrupted-move";
    WriteFile(interruptedMove / "Lume" / "account" / "account.json", "account");
    WriteFile(interruptedMove / "Sillune" / "application-settings.json", "{\"version\":1}");
    WriteRegistry(L"Software\\Sillune", L"LegacyMigrationPending", L"1");
    Expect(SetDataDirectoryChoice(""), "clear the explicit folder for the interrupted-upgrade scenario");
    useLocalAppData(interruptedMove);
    const auto chosenAfterInterrupt = root / "chosen-after-interrupt";
    Expect(SetDataDirectoryChoice(chosenAfterInterrupt.u8string()), "store a choice after an interrupted upgrade");
    ResetDataRootCacheForTests();
    error.clear();
    Expect(ApplyPendingDataMove(error) && error.empty(), "the move after an interrupted upgrade succeeds");
    Expect(fs::exists(chosenAfterInterrupt / "application-settings.json") &&
           fs::exists(chosenAfterInterrupt / "account" / "account.json"),
           "the chosen folder receives both halves of the interrupted upgrade");
    Expect(GetUserDataRootPath() == chosenAfterInterrupt.u8string(),
           "the chosen folder becomes the active root");

    RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
    RegCloseKey(isolated);
    RegDeleteTreeW(HKEY_CURRENT_USER, isolatedKey.c_str());
    if (previousLength && previousLength < std::size(previousLocalAppData))
        SetEnvironmentVariableW(L"LOCALAPPDATA", previousLocalAppData);
    else
        SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
    std::filesystem::remove_all(root);
}
