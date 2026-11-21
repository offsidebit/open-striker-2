// Host replacement for the Katana GD-ROM file system (libshinobi _gdFs*).
// On hardware these calls talk to the GD-ROM drive through the GFS driver;
// natively they are plain reads from the extracted tree.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <optional>
#include <vector>

namespace vs2::hle {
struct GfsFile {
    std::vector<std::uint8_t> bytes;
    std::size_t readCursor = 0;
};

// Mirrors _gdFsGetLE4 + _gdFsWaitCompleteReq semantics closely enough for the
// asset path: open by name, read the whole file in 2048-byte sectors.
std::optional<GfsFile> gdFsOpen(const std::string& root, const char* name);
}  // namespace vs2::hle
