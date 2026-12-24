#include "gfx/native_mesh.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kRamBytes = 0x1000000, kRamMask = kRamBytes - 1;
constexpr uint32_t kBodySizeOffset = 76, kBodyOffset = 80;   // in the mesh header
constexpr uint32_t kMaxBody = 0x40000;
constexpr uint32_t kRecordBytes = 32, kSharedRecordBytes = 8;
constexpr uint32_t kInlineRecord = 1;       // bit 0 of a record's first word; else the word after it says how far away it is
constexpr uint32_t kBlockTriangles = 0x08;  // separate triangles instead of strips
constexpr uint32_t kBlockContinues = 0x80;  // after a strip: another one follows, with a count but no flags

struct Entry {
    std::vector<uint8_t> source;   // the mesh's body as it was when `mesh` was made
    NativeMesh mesh;
    bool usable = false;
    uint32_t load = 0;             // g_load when it was last compared with the game's memory
    uint32_t usesLeft = 0;         // before it is compared again although nobody announced a change
    bool unannounced = false;      // it once changed like that: compared every time since
};
std::map<uint32_t, std::unique_ptr<Entry>> g_entries;   // by address of the mesh in RAM (offset)
uint32_t g_load = 1;

// Reads the body of a mesh into `mesh`. Returns false when it does not end where its header says.
bool read_body(const std::vector<uint8_t>& body, NativeMesh& mesh) {
    mesh = NativeMesh();
    const uint32_t size = static_cast<uint32_t>(body.size());
    const auto word_at = [&](uint32_t at) {
        uint32_t w;
        std::memcpy(&w, &body[at], 4);
        return w;
    };
    static std::vector<int32_t> vertexAt;   // by a record's position in words: its vertex, or -1
    static std::vector<uint32_t> records;   // where every vertex's record is
    vertexAt.assign(size / 4 + 1, -1);
    records.clear();

    uint32_t cursor = 0;
    while (cursor < size) {
        if (cursor + 8 > size) return false;
        const uint32_t flags = word_at(cursor);
        if (static_cast<int32_t>(flags) <= 0) return false;
        const bool separate = (flags & kBlockTriangles) != 0;
        cursor += 4;
        NativeMesh::Block block{cursor, 0, 0, static_cast<uint32_t>(mesh.triangles.size()), 0, 0, 0};
        uint32_t strips = separate ? word_at(cursor) : 1, length = separate ? 3 : word_at(cursor);
        cursor += 4;
        for (bool done = false; !done;) {
            if (length == 0 || strips == 0) return false;
            uint16_t corner[3] = {};
            for (uint32_t i = 0; i < length; ++i) {
                if (cursor + kSharedRecordBytes > size) return false;
                uint32_t data = cursor;
                if (word_at(cursor) & kInlineRecord) {
                    cursor += kRecordBytes;
                } else {
                    data = cursor + kSharedRecordBytes + word_at(cursor + 4);
                    cursor += kSharedRecordBytes;
                }
                if (data % 4 != 0 || data > size || size - data < kRecordBytes) return false;
                int32_t& vertex = vertexAt[data / 4];
                if (vertex < 0) {
                    if (records.size() > 0xFFFF) return false;
                    vertex = static_cast<int32_t>(records.size());
                    records.push_back(data);
                }
                corner[0] = corner[1];
                corner[1] = corner[2];
                corner[2] = static_cast<uint16_t>(vertex);
                block.beforeLast = block.records ? block.last : corner[2];
                block.last = corner[2];
                ++block.records;
                if (i >= 2) mesh.triangles.push_back({{corner[0], corner[1], corner[2]}, static_cast<uint16_t>(i & 1)});
            }
            if (separate) {
                done = --strips == 0;
            } else {
                done = true;
                if (cursor + 8 <= size) {
                    const uint32_t following = word_at(cursor);
                    if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                        length = word_at(cursor + 4);
                        cursor += 8;
                        done = false;
                    }
                }
            }
        }
        block.end = cursor;
        block.triangles = static_cast<uint32_t>(mesh.triangles.size()) - block.firstTriangle;
        mesh.blocks.push_back(block);
    }
    if (cursor != size || records.empty()) return false;

    mesh.vertexCount = static_cast<uint32_t>(records.size());
    mesh.vertices.resize((records.size() + 3) / 4);
    for (size_t i = 0; i < mesh.vertices.size() * 4; ++i) {
        float f[8];
        std::memcpy(f, &body[records[std::min(i, records.size() - 1)]], sizeof f);
        NativeMesh::Vertices& v = mesh.vertices[i / 4];
        const size_t lane = i % 4;
        v.x[lane] = f[0];
        v.y[lane] = f[1];
        v.z[lane] = f[2];
        v.n0[lane] = f[3];
        v.n1[lane] = f[4];
        v.n2[lane] = f[5];
        v.u[lane] = f[6];
        v.v[lane] = f[7];
    }
    return true;
}

}  // namespace

const NativeMesh* native_mesh_at(uint32_t address) {
    struct Recent {
        uint32_t address = 0;
        Entry* entry = nullptr;
    };
    static Recent recent[8192];
    static const bool alwaysCompare = std::getenv("VS2_MESH_CHECK") != nullptr;
    constexpr uint32_t kUsesUnchecked = 32;

    Recent& slot = recent[((address >> 3) ^ (address >> 15)) % 8192];
    if (slot.address == address && slot.entry->load == g_load && slot.entry->usesLeft != 0 && !alwaysCompare) {
        --slot.entry->usesLeft;
        return slot.entry->usable ? &slot.entry->mesh : nullptr;
    }
    const uint32_t size = load<uint32_t>(address + kBodySizeOffset);
    const uint32_t start = (address + kBodyOffset) & kRamMask;
    if (!is_ram(address) || size == 0 || size > kMaxBody || size % 4 != 0 || start + size > kRamBytes) return nullptr;
    const uint8_t* const body = g_ram + start;

    if (slot.address != address) {
        std::unique_ptr<Entry>& entry = g_entries[address & kRamMask];
        if (!entry) entry = std::make_unique<Entry>();
        slot = {address, entry.get()};
    }
    Entry& entry = *slot.entry;
    if (entry.source.size() != size || std::memcmp(entry.source.data(), body, size) != 0) {
        if (entry.load == g_load) {
            entry.unannounced = true;
            if (alwaysCompare) std::fprintf(stderr, "[mesh] %08X changed without notice\n", address);
        }
        // Lists built in RAM may still refer to the triangles until they are sent, within the frame.
        static std::vector<NativeMesh> replaced(4096);
        static size_t next = 0;
        replaced[next++ % replaced.size()] = std::move(entry.mesh);
        entry.source.assign(body, body + size);
        entry.usable = read_body(entry.source, entry.mesh);
    }
    entry.load = g_load;
    entry.usesLeft = entry.unannounced ? 0 : kUsesUnchecked + (address >> 4) % kUsesUnchecked;   // not all at once
    return entry.usable ? &entry.mesh : nullptr;
}

void native_meshes_written(uint32_t address, uint32_t bytes) {
    const uint32_t begin = address & kRamMask, end = begin + bytes;
    auto it = g_entries.lower_bound(begin < kMaxBody + kBodyOffset ? 0 : begin - kMaxBody - kBodyOffset);
    for (; it != g_entries.end() && it->first < end; ++it) {
        Entry& entry = *it->second;
        if (it->first + kBodyOffset + entry.source.size() > begin) entry.load = 0;
    }
}

void native_meshes_loaded() { ++g_load; }

namespace {
[[maybe_unused]] const bool g_registered = (g_discDataArrived = native_meshes_written, true);
}

}  // namespace vs2::game::gfx
