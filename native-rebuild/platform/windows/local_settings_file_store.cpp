#include "platform/windows/local_settings_file_store.h"

#include <windows.h>

#include <filesystem>
#include <iterator>
#include <cstdint>
#include <fstream>
#include <mutex>
#include <sstream>

namespace sillune::platform::windows {

bool LocalSettingsFileStore::ReadBounded(const std::string& path,std::size_t limit,std::string& out) const {
    if(path.empty())return false;
    std::ifstream input(std::filesystem::u8path(path),std::ios::binary|std::ios::ate);
    if(!input)return false;
    const auto length=input.tellg();
    if(length<0||static_cast<std::uint64_t>(length)>limit)return false;
    std::string value(static_cast<std::size_t>(length),'\0');
    input.seekg(0);
    if(!input.read(value.data(),static_cast<std::streamsize>(value.size()))||input.peek()!=std::char_traits<char>::eof())return false;
    out=std::move(value);return true;
}

bool LocalSettingsFileStore::Read(const std::string& path, std::string& out) const {
    if (path.empty()) return false;
    std::ifstream input(std::filesystem::u8path(path), std::ios::binary);
    if (!input) return false;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    out = buffer.str();
    return true;
}

bool LocalSettingsFileStore::Exists(const std::string& path) const {
    if (path.empty()) return false;
    std::error_code error;
    return std::filesystem::exists(std::filesystem::u8path(path), error);
}

bool LocalSettingsFileStore::Write(const std::string& path, const std::string& value) {
    if (path.empty() || value.size() > MAXDWORD) return false;
    const auto target = std::filesystem::u8path(path);
    HANDLE file = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, value.data(), static_cast<DWORD>(value.size()), &written, nullptr) &&
        written == value.size() && FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
}

bool LocalSettingsFileStore::Rename(const std::string& from, const std::string& to) {
    if (from.empty() || to.empty()) return false;
    const auto source = std::filesystem::u8path(from);
    const auto destination = std::filesystem::u8path(to);
    return MoveFileExW(source.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

bool LocalSettingsFileStore::Remove(const std::string& path) {
    if (path.empty()) return false;
    std::error_code error;
    std::filesystem::remove(std::filesystem::u8path(path), error);
    return !error;
}

namespace {
bool Writable(const std::filesystem::path& folder);
bool HasData(const std::filesystem::path& folder);
bool MoveLibrary(const std::filesystem::path& from, const std::filesystem::path& to);
bool MigrateDataRoot(const std::filesystem::path& from, const std::filesystem::path& to);
// Account credentials and to-dos are private to the Windows user: they live in
// that user's %LOCALAPPDATA%\Sillune folder by default. A folder chosen in
// Settings is kept in HKCU so it survives the move itself; a Lume installation
// upgraded to Sillune is folded into the Sillune folder once, see DataRootWide().
constexpr wchar_t DataKey[] = L"Software\\Sillune";
constexpr wchar_t LegacyDataKey[] = L"Software\\Lume";
constexpr wchar_t DataValue[] = L"DataDirectory";
constexpr wchar_t PendingValue[] = L"PendingDataDirectory";
// Set while an upgrade is being moved out of the Lume folder. It makes the next
// launch retry a move that a locked file interrupted, even though some data has
// already landed in the Sillune folder.
constexpr wchar_t MigrationValue[] = L"LegacyMigrationPending";
std::wstring ModuleFolder() {
    wchar_t module[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    if (!length || length >= std::size(module)) return {};
    return std::filesystem::path(module).parent_path().wstring();
}
std::wstring ReadRegistry(const wchar_t* name) {
    wchar_t value[32768]{};
    DWORD size = static_cast<DWORD>(sizeof(value)), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, DataKey, name, RRF_RT_REG_SZ, &type, value, &size) != ERROR_SUCCESS)
        return {};
    return value;
}
// Installs upgraded from Lume may still have a data directory chosen in Settings.
std::wstring ReadLegacyRegistry(const wchar_t* name) {
    wchar_t value[32768]{};
    DWORD size = static_cast<DWORD>(sizeof(value)), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, LegacyDataKey, name, RRF_RT_REG_SZ, &type, value, &size) != ERROR_SUCCESS)
        return {};
    return value;
}
bool WriteRegistry(const wchar_t* name, const std::wstring& value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, DataKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    const auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const bool ok = RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}
void DeleteRegistry(const wchar_t* name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, DataKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    RegDeleteValueW(key, name);
    RegCloseKey(key);
}
bool HasData(const std::filesystem::path& folder);
std::filesystem::path LegacyDataRoot() {
    wchar_t value[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", value, static_cast<DWORD>(std::size(value)));
    if (!length || length >= std::size(value)) return {};
    return std::filesystem::path(value) / L"Lume";
}
std::filesystem::path DefaultDataRoot() {
    wchar_t value[32768]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", value, static_cast<DWORD>(std::size(value)));
    if (!length || length >= std::size(value)) return {};
    return std::filesystem::path(value) / L"Sillune";
}
std::wstring NormalizedWidePath(const std::filesystem::path& value) {
    std::error_code error;
    auto absolute = std::filesystem::weakly_canonical(value, error);
    if (error) absolute = std::filesystem::absolute(value, error);
    auto text = absolute.lexically_normal().wstring();
    // Keep a drive root ("C:\") intact; drop separators everywhere else so a
    // trailing slash does not change the comparison.
    while (text.size() > 3 && (text.back() == L'\\' || text.back() == L'/')) text.pop_back();
    return text;
}
// Windows paths are case-insensitive, so compare them the same way.
bool SameOrInside(const std::filesystem::path& child, const std::filesystem::path& parent) {
    if (child.empty() || parent.empty()) return false;
    const auto inner = NormalizedWidePath(child);
    const auto outer = NormalizedWidePath(parent);
    if (outer.empty() || inner.size() < outer.size()) return false;
    if (CompareStringOrdinal(inner.c_str(), static_cast<int>(outer.size()),
                             outer.c_str(), static_cast<int>(outer.size()), TRUE) != CSTR_EQUAL)
        return false;
    return inner.size() == outer.size() || inner[outer.size()] == L'\\' || inner[outer.size()] == L'/';
}
bool SamePath(const std::filesystem::path& left, const std::filesystem::path& right) {
    return SameOrInside(left, right) && SameOrInside(right, left);
}
// The root in effect before any migration side effect runs. ApplyPendingDataMove
// needs this without filling the cache, because a successful move changes the
// registry value that the cached root would otherwise keep pointing at.
std::filesystem::path ResolveDataRoot() {
    const auto chosen = ReadRegistry(DataValue);
    if (!chosen.empty() && Writable(chosen)) return chosen;
    // An explicit directory chosen before the rename still wins. Old Lume wrote
    // its own default folder to that value, which is not an explicit choice and
    // must follow the new default instead.
    const auto legacyChosen = ReadLegacyRegistry(DataValue);
    if (!legacyChosen.empty() &&
        !SamePath(std::filesystem::path(legacyChosen), LegacyDataRoot()) &&
        Writable(legacyChosen))
        return legacyChosen;
    const auto fresh = DefaultDataRoot();
    const auto legacy = LegacyDataRoot();
    // Upgrades still start on the Lume folder when that is where the data is;
    // DataRootWide() then moves it into the Sillune folder once. A pending marker
    // keeps retrying after an interrupted move, when both folders hold data.
    if (!fresh.empty() && !legacy.empty() && HasData(legacy) &&
        (ReadRegistry(MigrationValue) == L"1" || !HasData(fresh)))
        return legacy;
    return fresh;
}
std::mutex& DataRootMutex() {
    static std::mutex value;
    return value;
}
std::wstring& CachedDataRoot() {
    static std::wstring value;
    return value;
}
bool& DataRootResolved() {
    static bool value = false;
    return value;
}
const std::wstring& DataRootWide() {
    std::lock_guard<std::mutex> lock(DataRootMutex());
    if (!DataRootResolved()) {
        auto current = ResolveDataRoot();
        const auto fresh = DefaultDataRoot();
        const auto legacy = LegacyDataRoot();
        // A crash after the move completed can leave the marker behind; it must
        // not force newly created Lume data into Sillune later.
        if (ReadRegistry(MigrationValue) == L"1" && !HasData(legacy))
            DeleteRegistry(MigrationValue);
        // Upgrade in place once: the whole Lume folder is renamed to the Sillune
        // default, so accounts, to-dos, settings and the WebView2 profile keep
        // working without a copy. If the move fails the Lume folder stays in use.
        if (!fresh.empty() && !legacy.empty() && SamePath(current, legacy) && HasData(legacy)) {
            WriteRegistry(MigrationValue, L"1");
            // Only switch once the Sillune folder covers every legacy entry: a
            // failed move must not split the profile between the two folders.
            if (MigrateDataRoot(legacy, fresh)) {
                DeleteRegistry(MigrationValue);
                current = fresh;
            }
        }
        CachedDataRoot() = current.wstring();
        DataRootResolved() = true;
    }
    return CachedDataRoot();
}
bool HasData(const std::filesystem::path& folder) {
    std::error_code error;
    // A Lume data folder may predate application-settings.json; any of the
    // per-feature preference files is enough to keep using it after the rename.
    return std::filesystem::exists(folder / L"application-settings.json", error) ||
        std::filesystem::exists(folder / L"account", error) ||
        std::filesystem::exists(folder / L"todo-data", error) ||
        std::filesystem::exists(folder / L"ui-preferences.json", error) ||
        std::filesystem::exists(folder / L"music-preferences.json", error) ||
        std::filesystem::exists(folder / L"calendar-preferences.json", error) ||
        std::filesystem::exists(folder / L"wallpaper-preferences.json", error) ||
        std::filesystem::exists(folder / L"dock-preferences.json", error);
}
std::string PathUnderSillune(const wchar_t* relative, bool createLeaf) {
    const auto& root = DataRootWide();
    if (root.empty()) return {};
    const std::filesystem::path target = std::filesystem::path(root) / relative;
    std::error_code error;
    std::filesystem::create_directories(createLeaf ? target : target.parent_path(), error);
    if (error) return {};
    const auto wide = target.wstring();
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(bytes > 0 ? bytes : 0), '\0');
    if (bytes > 0) {
        WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, result.data(), bytes, nullptr, nullptr);
        result.resize(static_cast<std::size_t>(bytes - 1));
    }
    return result;
}
std::string PreferencesPath(const wchar_t* filename) { return PathUnderSillune(filename, false); }
}
std::string GetUiPreferencesPath() { return PreferencesPath(L"ui-preferences.json"); }
std::string GetCalendarPreferencesPath() { return PreferencesPath(L"calendar-preferences.json"); }
std::string GetPerformancePreferencesPath() { return PreferencesPath(L"performance-preferences.json"); }
std::string GetPomodoroPreferencesPath() { return PreferencesPath(L"pomodoro-preferences.json"); }
std::string GetCountdownPreferencesPath() { return PreferencesPath(L"countdown-preferences.json"); }
std::string GetMomentsPreferencesPath() { return PreferencesPath(L"moments-preferences.json"); }
std::string GetSpectrumPreferencesPath() { return PreferencesPath(L"spectrum-preferences.json"); }
std::string GetAlmanacPreferencesPath() { return PreferencesPath(L"almanac-preferences.json"); }
std::string GetTodayTodoPreferencesPath(){return PreferencesPath(L"today-todo-preferences.json");}
std::string GetWeatherPreferencesPath() { return PreferencesPath(L"weather-preferences.json"); }
std::string GetOrganizerPreferencesPath() { return PreferencesPath(L"organizer-preferences.json"); }
std::string GetRadialPreferencesPath() { return PreferencesPath(L"radial-preferences.json"); }
std::string GetDockPreferencesPath() { return PreferencesPath(L"dock-preferences.json"); }
std::string GetDynamicIslandPreferencesPath() { return PreferencesPath(L"dynamic-island-preferences.json"); }
std::string GetDesktopIconsPreferencesPath() { return PreferencesPath(L"desktop-icons-preferences.json"); }
std::string GetTaskbarPreferencesPath() { return PreferencesPath(L"taskbar-state.json"); }
std::string GetMinimizePreferencesPath() { return PreferencesPath(L"minimize-animation-preferences.json"); }
std::string GetMusicPreferencesPath() { return PreferencesPath(L"music-preferences.json"); }
std::string GetSilluneDataRootPath() {
    const auto& root = DataRootWide();
    if (root.empty()) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, root.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string result(static_cast<std::size_t>(bytes - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, root.c_str(), -1, result.data(), bytes, nullptr, nullptr);
    return result;
}
std::string GetMusicBackgroundRootPath() { return PathUnderSillune(L"MusicBackground", true); }
std::string GetMusicBackgroundPreferencesPath() {
    const auto root = GetMusicBackgroundRootPath();
    return root.empty() ? std::string{} : (std::filesystem::u8path(root) / "music-background.json").u8string();
}
namespace {
std::string Utf8Path(const std::filesystem::path& path) {
    const auto wide = path.wstring();
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(bytes > 0 ? bytes : 0), '\0');
    if (bytes > 0) {
        WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), -1, result.data(), bytes, nullptr, nullptr);
        result.resize(static_cast<std::size_t>(bytes - 1));
    }
    return result;
}
bool Writable(const std::filesystem::path& folder) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) return false;
    const auto probe = folder / L".sillune-write-probe";
    const HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}
// Moves a folder from one location to another. Same volume: one rename.
// Across volumes the copy is staged beside the target and only renamed into
// place once complete, so an interrupted move leaves the source in use.
bool MoveLibrary(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    if (std::filesystem::exists(to, error) && std::filesystem::is_empty(to, error)) std::filesystem::remove(to, error);
    error.clear();
    std::filesystem::rename(from, to, error);
    if (!error) return true;
    const auto staging = std::filesystem::path(to).concat(L".moving");
    std::filesystem::remove_all(staging, error);
    error.clear();
    std::filesystem::copy(from, staging, std::filesystem::copy_options::recursive, error);
    if (!error) std::filesystem::rename(staging, to, error);
    if (error) { std::filesystem::remove_all(staging, error); return false; }
    std::filesystem::remove_all(from, error);
    return true;
}
// True when every entry still in from also exists in to. A source that could
// not be deleted after a successful copy is a harmless duplicate; an entry that
// never reached the target has to keep the old folder in use.
bool CoversContent(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    if (!std::filesystem::exists(from, error)) return true;
    for (std::filesystem::directory_iterator entry(from, error), end; !error && entry != end; entry.increment(error)) {
        std::error_code existsError;
        if (!std::filesystem::exists(to / entry->path().filename(), existsError)) return false;
    }
    return !error;
}
// One-time upgrade of a Lume data folder into the Sillune default. A plain
// rename keeps the whole profile (data and WebView2 cache) together. A Sillune
// folder may already exist without data — a 1.1.x build created the WebView2
// profile there while still storing data in Lume — so each entry missing from it
// is moved on its own, and existing entries are left untouched.
bool MigrateDataRoot(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code error;
    if (!std::filesystem::exists(to, error)) return MoveLibrary(from, to) && CoversContent(from, to);
    std::filesystem::create_directories(to, error);
    if (error) return false;
    for (std::filesystem::directory_iterator entry(from, error), end; !error && entry != end; entry.increment(error)) {
        const auto target = to / entry->path().filename();
        std::error_code existsError;
        if (std::filesystem::exists(target, existsError)) continue;
        MoveLibrary(entry->path(), target);
    }
    return CoversContent(from, to);
}
}  // namespace

// Wallpapers live beside the installed program, on the drive the user chose,
// not under %LOCALAPPDATA% on C:. If that folder cannot be written (a protected
// install location) the per-user folder is used instead. A library still in the
// per-user folder from an earlier version is moved over once.
std::string GetWallpaperRootPath() {
    wchar_t module[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    if (!length || length >= std::size(module)) return PathUnderSillune(L"Wallpapers", true);
    return GetWallpaperRootPathFor(std::filesystem::path(module).parent_path().wstring());
}
std::string GetWallpaperRootPathFor(const std::wstring& programFolder) {
    return GetWallpaperRootPathFor(programFolder, {});
}
std::string GetWallpaperRootPath(const std::string& preferred) {
    wchar_t module[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)));
    if (!length || length >= std::size(module)) return PathUnderSillune(L"Wallpapers", true);
    return GetWallpaperRootPathFor(std::filesystem::path(module).parent_path().wstring(), preferred);
}
std::string GetWallpaperRootPathFor(const std::wstring& programFolder, const std::string& preferred) {
    // A directory the user picked in Settings wins, as long as it can be written.
    if (!preferred.empty()) {
        const auto chosen = std::filesystem::u8path(preferred);
        if (chosen.is_absolute() && Writable(chosen)) return Utf8Path(chosen);
    }
    // After a Lume upgrade the old library may already live in the Sillune data
    // folder, either because the whole folder was renamed or because it was moved
    // before the root migration ran.
    const auto silluneLibrary = Utf8Path(DefaultDataRoot() / L"Wallpapers");
    const auto legacyLibrary = Utf8Path(LegacyDataRoot() / L"Wallpapers");
    const auto target = std::filesystem::path(programFolder) / L"Wallpapers";
    const auto hasLibrary = [](const std::filesystem::path& folder) {
        std::error_code error;
        return std::filesystem::exists(folder / "library.json", error);
    };
    if (!Writable(target)) {
        if (!silluneLibrary.empty() && hasLibrary(std::filesystem::u8path(silluneLibrary)))
            return silluneLibrary;
        return legacyLibrary.empty() ? PathUnderSillune(L"Wallpapers", true) : legacyLibrary;
    }
    std::error_code error;
    if (!std::filesystem::exists(target / "library.json", error)) {
        for (const auto& candidate : {silluneLibrary, legacyLibrary}) {
            if (candidate.empty() || !hasLibrary(std::filesystem::u8path(candidate))) continue;
            const auto source = std::filesystem::u8path(candidate);
            std::error_code sameError;
            if (std::filesystem::equivalent(source, target, sameError)) break;
            // A failed move keeps using the library where it still is.
            if (!MoveLibrary(source, target)) return candidate;
            break;
        }
    }
    return Utf8Path(target);
}
std::string GetUserDataRootPath() {
    const auto& root = DataRootWide();
    if (root.empty()) return {};
    return Utf8Path(std::filesystem::path(root));
}
bool SetDataDirectoryChoice(const std::string& directory) {
    if (directory.empty()) {
        DeleteRegistry(PendingValue);
        DeleteRegistry(DataValue);
        return true;
    }
    const auto chosen = std::filesystem::u8path(directory);
    if (!chosen.is_absolute() || !Writable(chosen)) return false;
    // Choosing the folder already in use leaves nothing to move on restart.
    if (SamePath(chosen, std::filesystem::path(DataRootWide()))) {
        DeleteRegistry(PendingValue);
        return true;
    }
    return WriteRegistry(PendingValue, chosen.wstring());
}
std::string PendingDataDirectory() {
    const auto pending = ReadRegistry(PendingValue);
    return pending.empty() ? std::string{} : Utf8Path(std::filesystem::path(pending));
}
void ResetDataRootCacheForTests() {
    std::lock_guard<std::mutex> lock(DataRootMutex());
    CachedDataRoot().clear();
    DataRootResolved() = false;
}
bool ApplyPendingDataMove(std::string& error) {
    error.clear();
    const auto pending = ReadRegistry(PendingValue);
    const auto effective = ReadRegistry(DataValue);
    if (pending.empty()) {
        // No folder chosen in Settings: resolve the root once, which also folds
        // an upgraded Lume installation into the Sillune folder.
        DataRootWide();
        return true;
    }
    // Resolve without caching: after a successful move the cached root would
    // still point at the old folder for the rest of this launch.
    auto current = effective.empty() ? ResolveDataRoot() : std::filesystem::path(effective);
    const auto legacy = LegacyDataRoot();
    const auto fresh = DefaultDataRoot();
    if (effective.empty() && ReadRegistry(MigrationValue) == L"1" &&
        !fresh.empty() && SamePath(current, legacy)) {
        // The default upgrade was interrupted, so some data is already in the
        // Sillune folder. Finish it first: moving only what is left in Lume
        // would leave the chosen folder incomplete.
        if (!MigrateDataRoot(legacy, fresh)) {
            error = "data-move";
            return false;
        }
        DeleteRegistry(MigrationValue);
        current = fresh;
    }
    const std::filesystem::path target(pending);
    if (SamePath(target, current)) {
        // Picking the folder already in use is not a move; continue with the
        // normal default handling, including a pending Lume upgrade.
        DeleteRegistry(PendingValue);
        DataRootWide();
        return true;
    }
    if (!target.is_absolute() || SameOrInside(target, current) || SameOrInside(current, target)) {
        // A folder inside the data root (or one that contains it) cannot be
        // moved into itself.
        error = "data-move-invalid";
        DeleteRegistry(PendingValue);
        return false;
    }
    if (HasData(target)) {
        // Both folders hold data; switching would silently orphan one of them.
        error = "data-move-target-not-empty";
        DeleteRegistry(PendingValue);
        return false;
    }
    if (HasData(current)) {
        std::error_code createError;
        std::filesystem::create_directories(target.parent_path(), createError);
        if (createError || !MoveLibrary(current, target)) {
            // Keep the pending choice so a transient lock (antivirus, a stale
            // handle) can be retried on the next launch.
            error = "data-move";
            return false;
        }
    }
    if (!WriteRegistry(DataValue, target.wstring())) {
        error = "data-move";
        return false;
    }
    DeleteRegistry(PendingValue);
    // The chosen folder replaces the Lume upgrade; a retry is no longer useful.
    DeleteRegistry(MigrationValue);
    return true;
}
std::string GetApplicationSettingsPath() { return PreferencesPath(L"application-settings.json"); }
std::string GetDiagnosticsPath() { return PreferencesPath(L"diagnostics.json"); }
std::string GetAccountRootPath() { return PathUnderSillune(L"Account", true); }

}  // namespace sillune::platform::windows
