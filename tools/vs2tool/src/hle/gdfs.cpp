#include "gdfs.h"
#include <fstream>
#include <iterator>
#include <string>

namespace vs2::hle {
std::optional<GfsFile> gdFsOpen(const std::string& root, const char* name) {
    if (!name || !*name) return std::nullopt;
    std::ifstream f(root + "/" + name, std::ios::binary);
    if (!f) return std::nullopt;
    GfsFile out;
    out.bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return out;
}
}  // namespace vs2::hle
