#pragma once
// Test-only cleanup for WebView2 verification profiles. Verification runs use
// per-process user data directories under the test binary; failed runs can
// leave them (and the shared UiRecovery cache) in the build tree.
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace sillune::test {
inline std::filesystem::path ExecutableDirectory() {
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return {};
    path.resize(length);
    return std::filesystem::path(path).parent_path();
}
inline bool ProcessAlive(unsigned long pid) {
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    // A profile owned by a process we cannot inspect must be treated as live;
    // deleting it could pull the user data folder out from under that process.
    if (!process) return GetLastError() == ERROR_ACCESS_DENIED;
    if (WaitForSingleObject(process, 0) != WAIT_TIMEOUT) {
        CloseHandle(process);
        return false;
    }
    wchar_t image[32768]{};
    DWORD length = static_cast<DWORD>(sizeof(image) / sizeof(image[0]));
    const bool known = QueryFullProcessImageNameW(process, 0, image, &length) != FALSE;
    CloseHandle(process);
    // Windows reuses PIDs. Only a live binary from this build tree can own a
    // verification profile; an unrelated process with a recycled PID cannot.
    // A failed image query means a protected system process, not a test binary.
    if (!known) return false;
    const auto directory = std::filesystem::path(std::wstring(image, length)).parent_path();
    const auto build = ExecutableDirectory();
    return directory == build || directory == build / L"tests" / L"unit";
}
inline std::vector<std::filesystem::path> ProfileDirectories(const std::filesystem::path& base) {
    std::vector<std::filesystem::path> profiles;
    std::error_code error;
    for (std::filesystem::directory_iterator it(base, error), end; !error && it != end;
         it.increment(error)) {
        std::error_code typeError;
        if (it->is_directory(typeError) && !typeError) profiles.push_back(it->path());
    }
    return profiles;
}
inline unsigned long ProfilePid(const std::filesystem::path& path) {
    const auto name = path.filename().wstring();
    wchar_t* tail = nullptr;
    const auto pid = std::wcstoul(name.c_str(), &tail, 10);
    return tail && *tail == L'\0' ? pid : 0;
}
// A profile whose directory has not been touched for an hour cannot belong to a
// running test; interactive tests finish in seconds. This also distinguishes
// stale profiles from protected system processes whose PID was recycled.
inline bool TouchedRecently(const std::filesystem::path& profile) {
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(profile, error);
    if (error) return true;
    return std::filesystem::file_time_type::clock::now() - stamp < std::chrono::hours(1);
}
inline bool ProfileInUse(const std::filesystem::path& profile) {
    const auto pid = ProfilePid(profile);
    if (!pid || pid == GetCurrentProcessId()) return false;
    return ProcessAlive(pid) && TouchedRecently(profile);
}
// Removes this process's profile and any profile whose owner has exited.
inline void RemoveStaleProfiles(const std::filesystem::path& base) {
    for (const auto& profile : ProfileDirectories(base)) {
        const auto pid = ProfilePid(profile);
        if (!pid) continue;
        if (pid == GetCurrentProcessId() || !ProfileInUse(profile)) {
            std::error_code error;
            std::filesystem::remove_all(profile, error);
        }
    }
}
// WebView2 keeps files open until its browser process exits, so retry briefly
// instead of failing the test over a lock that clears within a few hundred ms.
inline void RemoveOwnProfile(const std::filesystem::path& base) {
    const auto profile = base / std::to_wstring(GetCurrentProcessId());
    for (unsigned attempt = 0; attempt < 100; ++attempt) {
        std::error_code error;
        std::filesystem::remove_all(profile, error);
        if (!std::filesystem::exists(profile)) return;
        Sleep(50);
    }
}
inline bool OtherProfileProcessAlive(const std::filesystem::path& base) {
    for (const auto& profile : ProfileDirectories(base)) {
        if (ProfileInUse(profile)) return true;
    }
    return false;
}
// The recovery cache is shared by every process using the same build identity.
// Remove it only when no sibling verification process can still be reading it.
inline void RemoveRecoveryCacheIfIdle(const std::filesystem::path& base) {
    if (OtherProfileProcessAlive(base)) return;
    std::error_code error;
    std::filesystem::remove_all(base / L"UiRecovery", error);
}
}
