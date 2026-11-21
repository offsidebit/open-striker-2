// Asset layer for the Virtua Striker 2 native port.
//
// The Dreamcast engine addresses assets by integer id through a 705-entry
// name table (see docs/02-executable-and-engine.md §5).  On the console the
// bytes come from the GD-ROM via the Katana GFS API; here they come straight
// from the extracted directory, which is the whole point of the porting seam.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vs2 {

// Verified layout of a .POL model header (see docs/03-asset-formats.md).
// All fields little-endian.  `fileSize` is checked against the real size.
struct PolHeader {
    uint32_t magic;       // 0x00000200
    uint32_t buildDate;   // 0x1999MMDD
    uint32_t unk08;
    uint32_t unk0c;
    uint32_t headerSize;  // 0x00000030
    uint32_t unk14;
    uint32_t fileSize;
    uint32_t unk1c;
    uint32_t reserved[4];
};

class AssetDb {
public:
    // `root` is the directory holding the extracted session-B files.
    explicit AssetDb(std::string root);

    std::size_t size() const { return kCount; }
    const char* name(std::size_t id) const;

    // Returns the asset id for a filename, or SIZE_MAX.
    std::size_t find(const std::string& filename) const;

    // Reads an asset from the extracted tree.  This replaces
    // 0C122F6C / gdFsOpen+gdFsGetLE4+gdFsClose on the console.
    std::optional<std::vector<std::uint8_t>> load(std::size_t id) const;

private:
    std::string root_;
    static constexpr std::size_t kCount = 705;
};

std::optional<PolHeader> parsePolHeader(const std::vector<std::uint8_t>& data);

}  // namespace vs2
