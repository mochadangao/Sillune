#include "platform/windows/taskbar/taskbar_payload.h"
#include "platform/windows/diagnostics/runtime_log.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace sillune::platform::windows {
namespace {
struct Entry { const wchar_t* file; const char* x64; const char* arm64; };
constexpr Entry Files[] = {
    {L"Assets/SplashScreen.jpeg", "2E18F60892B528DE45B01A79DD07C45CBF5760539663F5FEA74115DEDB137CC4", "2E18F60892B528DE45B01A79DD07C45CBF5760539663F5FEA74115DEDB137CC4"},
    {L"Assets/SplashScreen.scale-400.jpeg", "4C9634AC99EF09BA7A503E269C6FE388323D9C20627E04C5DB339BBF5CA3B738", "4C9634AC99EF09BA7A503E269C6FE388323D9C20627E04C5DB339BBF5CA3B738"},
    {L"ExplorerHooks.dll", "6D58F3C95DF0157AD357AE6954A657DE92CCB7CD0F0589817CC2964BC34CC589", "4204C6AF06BC48B7E4B5FB917C851E68441C9C92C5D64871D6D1CBB6733E574B"},
    {L"ExplorerTAP.dll", "C7EA1523C3A695E33784D0D4D06B62E92E7B4B317FB8C83B1D4ADD8FAFBF9F6E", "B4A843BD285DE24138879235FB2B7AF9206603951D8FD7D898AEFCB23E9F3182"},
    {L"SilluneTaskbarCore.exe", "BC645882E7FEFFAAE121B1E24BF4485B5C57261D7AD21EE35D4F210265BE3A59", "D61373EDC3CF48B05B643A740CA614EB35BE1658A82BE1631C39094ED833128E"},
    {L"ProgramLog.dll", "0A15895ED3F9456AF75DC8AD4EC70769429B1734C8C2ECBDACE322C2547C8629", "E2E255126A1D120DDF0160231717E02A1FA6749926617AB0A11863C935D70245"},
    {L"resources.pri", "18E547BCD38F54C8380BAF8A1781347262DDCAC480C6D27D1BFC7489C23257AC", "18E547BCD38F54C8380BAF8A1781347262DDCAC480C6D27D1BFC7489C23257AC"},
    {L"Xaml.dll", "E5BBB0767E5735466F9E13F4C6A441CC50DF891CEB8E39D23B676C676A9511E3", "9B4BC015E4E654E26F5FA8E1E929422B64EB0BF279331EB2F41C4DD88592B6C3"},
    {L"msvcp140.dll", "0F885B509A685D2BBFA652FED26B5FB31D88FBDAB0A978C641D1C7B8AA460AA9", "045FAEAB0B5710816AE160EA20DAE8495FFC11BB51FECA15D22AAF7FF3752CB3"},
    {L"msvcp140_atomic_wait.dll", "640B2AEFCED484D0368EEA5BDD06ADDD0658A3A70A49256E560D6923B404A479", "4384E35592B7BE1F0B80718EBA2F779060D73C3E232EB1BFADF8A4CB9B14601F"},
    {L"vcruntime140.dll", "D5E4D9A3E835FA679450145D6A7D94E36573A509317111904D9B3712C30D9066", "D8A8513921544569837E400D37CC71302819967AE6DEFA932266A7ECB41DBAF9"},
    {L"vcruntime140_1.dll", "1F2D41C4AA5DB0BC33EBF7B66D72943A817D7CE6CBE880502A9403823633093F", nullptr},
    {L"frameworks/VCLibs.appx", "9C17B521F9D690A1F504DA5108ED6EEC5669EB3A8FD1331EEF43E40D84E74283", "C73D0F55DDA331F9DCBEFC99FF5A420B62120773D2917387639382AA478533EE"},
    {L"frameworks/Microsoft.UI.Xaml.2.8.appx", "1421DBA0B7F1DA87E6AD52E17C25D38BCD2159BD7F91C85034CFA837238ABAAA", "052AB1507191902467340A3856BE4A77C3A6AD51A7A33CAE54CC1F5C813E500A"}
};
constexpr auto ManifestHash = "CCBAAD972A4F382A67B68E1D7335FA6CEAC8E1B88069C0061661387086317259";
constexpr auto SettingsHash = "A315CA5250A566015ECCC0FE6D7E21C2B4EF571E70B878667C85F3E6D4054AAA";
bool NoReparse(const std::filesystem::path& path) {
    if (!path.is_absolute()) return false;
    auto current = path.root_path();
    for (const auto& component : path.relative_path()) {
        if (component == L".." || component == L".") return false;
        current /= component;
        const DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }
    return true;
}
bool HashMatches(const std::filesystem::path& path, const char* expected) {
    if (!NoReparse(path)) return false;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length < 0 || length > 32 * 1024 * 1024) return false;
    input.seekg(0);
    BCRYPT_ALG_HANDLE algorithm = nullptr; BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    DWORD size = 0, copied = 0;
    bool ok = BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&size),
                               sizeof(size), &copied, 0) >= 0;
    std::vector<unsigned char> object(ok ? size : 0);
    if (ok) ok = BCryptCreateHash(algorithm, &hash, object.data(), size, nullptr, 0, 0) >= 0;
    std::array<char, 65536> bytes{};
    while (ok && input) {
        input.read(bytes.data(), bytes.size());
        if (input.gcount() > 0)
            ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(bytes.data()),
                                static_cast<ULONG>(input.gcount()), 0) >= 0;
    }
    if (!input.eof()) ok = false;
    std::array<unsigned char, 32> digest{};
    if (ok) ok = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (!ok) return false;
    std::string actual; actual.reserve(64);
    for (const auto value : digest) {
        actual.push_back("0123456789ABCDEF"[value >> 4]);
        actual.push_back("0123456789ABCDEF"[value & 15]);
    }
    return actual == expected;
}
bool ContainsUtf16Token(const std::filesystem::path& path, std::wstring_view token) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) return false;
    const auto length = input.tellg();
    if (length <= 0 || length > 32 * 1024 * 1024) return false;
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (input.gcount() != static_cast<std::streamsize>(bytes.size())) return false;
    const auto* needle = reinterpret_cast<const unsigned char*>(token.data());
    return std::search(bytes.begin(), bytes.end(), needle, needle + token.size() * sizeof(wchar_t)) != bytes.end();
}
// Antivirus scanners can open a newly written temporary file without sharing
// delete access, so an immediate replace fails with ERROR_ACCESS_DENIED. Keep
// the verified temporary file and retry briefly instead of reporting payload
// corruption.
bool ReplaceStagedFile(const std::filesystem::path& temporary, const std::filesystem::path& target) {
    constexpr int kAttempts = 20;
    constexpr DWORD kRetryDelayMs = 100;
    for (int attempt = 0; attempt < kAttempts; ++attempt) {
        if (MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        const DWORD error = GetLastError();
        if (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION) return false;
        Sleep(kRetryDelayMs);
    }
    return false;
}
bool StageFile(const std::filesystem::path& source, const std::filesystem::path& target, const char* hash) {
    if (!NoReparse(source) || !NoReparse(target)) return false;
    if (HashMatches(target, hash)) return true;
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
    if (error || !NoReparse(target.parent_path())) return false;
    const auto temporary = std::filesystem::path(target.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    if (!NoReparse(temporary) || !CopyFileW(source.c_str(), temporary.c_str(), FALSE)) return false;
    const bool ok = HashMatches(temporary, hash) && ReplaceStagedFile(temporary, target);
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}
bool IsFrameworkFile(const Entry& file) {
    return std::wstring_view(file.file).rfind(L"frameworks/", 0) == 0;
}
}  // namespace
taskbar::Error VerifyTaskbarPayload(const std::filesystem::path& root, bool arm64,
                                    bool frameworksOptional) {
    if (root.empty() || !NoReparse(root)) return taskbar::Error::MissingPayload;
    if (!HashMatches(root / L"SHA256SUMS.txt", ManifestHash) ||
        !HashMatches(root / L"settings.json", SettingsHash)) return taskbar::Error::PayloadIntegrity;
    for (const auto& file : Files) {
        const auto hash = arm64 ? file.arm64 : file.x64;
        if (!hash) continue;
        const auto path = root / (arm64 ? L"arm64" : L"x64") / file.file;
        if (frameworksOptional && IsFrameworkFile(file)) {
            std::error_code error;
            if (!std::filesystem::is_regular_file(path, error)) continue;
        }
        if (!HashMatches(path, hash))
            return taskbar::Error::PayloadIntegrity;
    }
    const auto core = root / (arm64 ? L"arm64" : L"x64") / L"SilluneTaskbarCore.exe";
    // The shell starts every production core with this status argument. A
    // binary without the exact UTF-16 token would ignore it or exit, so reject
    // it here instead of waiting out the 42-second start timeout.
    if (!ContainsUtf16Token(core, TaskbarCoreStatusFileArgument)) {
        diag::Log("taskbar", "verified core does not implement the status-file protocol");
        return taskbar::Error::PayloadIntegrity;
    }
    return taskbar::Error::None;
}
taskbar::Error StageTaskbarPayload(const TaskbarPaths& paths, bool arm64,
                                  const std::atomic_bool& cancel,
                                  std::filesystem::path& executable,
                                  const std::filesystem::path& frameworksSource,
                                  bool skipFrameworks) {
    if (cancel) return taskbar::Error::Cancelled;
    const bool frameworksOptional = skipFrameworks || !frameworksSource.empty();
    const auto verified = VerifyTaskbarPayload(paths.payloadRoot, arm64, frameworksOptional);
    if (verified != taskbar::Error::None) return verified;
    if (paths.cacheRoot.empty() || !NoReparse(paths.cacheRoot)) return taskbar::Error::MissingPayload;
    const auto architecture = arm64 ? L"arm64" : L"x64";
    const auto destination = paths.cacheRoot / L"2026.1" / architecture;
    for (const auto& file : Files) {
        if (cancel) return taskbar::Error::Cancelled;
        const auto hash = arm64 ? file.arm64 : file.x64;
        if (!hash) continue;
        const bool framework = IsFrameworkFile(file);
        if (framework && skipFrameworks) continue;
        auto source = paths.payloadRoot / architecture / file.file;
        if (framework && !frameworksSource.empty())
            source = frameworksSource / std::filesystem::path(file.file).filename();
        if (!StageFile(source, destination / file.file, hash)) return taskbar::Error::PayloadIntegrity;
    }
    if (!StageFile(paths.payloadRoot / L"settings.json", destination / L"settings.json", SettingsHash))
        return taskbar::Error::PayloadIntegrity;
    executable = destination / L"SilluneTaskbarCore.exe";
    return taskbar::Error::None;
}
}  // namespace sillune::platform::windows
