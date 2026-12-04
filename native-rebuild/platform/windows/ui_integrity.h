#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include <cstdint>

namespace sillune::platform::windows {
struct UiIntegrityEntry {
    std::wstring relative;
    std::uint64_t bytes;
    std::string sha256;
};
struct UiIntegrityResult {
    std::filesystem::path directory;
    std::wstring failedFile;
    unsigned damaged=0;
    bool recovered=false;
};
// Expected digests are compiled into this executable, independent of loose files.
const std::vector<UiIntegrityEntry>& BuiltUiManifest();
const char* BuiltUiIdentity();
// A damaged installation uses its verified backup, or a verified per-user mirror.
// No user settings,
// running processes or administrator-owned installation files are changed.
UiIntegrityResult PrepareUiDirectory(const std::filesystem::path& ui,
    const std::filesystem::path& backup,const std::filesystem::path& cache,
    const std::vector<UiIntegrityEntry>& entries);
// Size and last write time of one manifest file, read without opening it.
struct UiFileStamp {
    std::uint64_t bytes=0;
    std::uint64_t lastWrite=0;
    bool operator==(const UiFileStamp& other)const{return bytes==other.bytes&&lastWrite==other.lastWrite;}
};
// One stamp per manifest entry, in manifest order. Equal stamps mean no file
// of an already verified tree was written since, so its hashes need no second
// read. Empty when any entry is missing, is not a plain file or sits behind a
// reparse point: such a tree always takes the full PrepareUiDirectory check.
std::vector<UiFileStamp> StampUiDirectory(const std::filesystem::path& ui,
    const std::vector<UiIntegrityEntry>& entries);
}
