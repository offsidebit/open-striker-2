#include "gfx/native_mesh.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <vector>
#include <emmintrin.h>
#include <sys/mman.h>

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

// A mesh as read_body collects it.
struct Collected {
    std::vector<NativeMesh::Block> blocks;
    std::vector<render::MeshTriangle> triangles;
    std::vector<uint32_t> records;   // where every vertex's record is
};

// Reads the body of a mesh. Returns false when it does not end where its header says.
bool read_body(const std::vector<uint8_t>& body, Collected& mesh) {
    mesh.blocks.clear();
    mesh.triangles.clear();
    mesh.records.clear();
    const uint32_t size = static_cast<uint32_t>(body.size());
    const auto word_at = [&](uint32_t at) {
        uint32_t w;
        std::memcpy(&w, &body[at], 4);
        return w;
    };
    static std::vector<int32_t> vertexAt;   // by a record's position in words: its vertex, or -1
    vertexAt.assign(size / 4 + 1, -1);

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
                    if (mesh.records.size() > 0xFFFF) return false;
                    vertex = static_cast<int32_t>(mesh.records.size());
                    mesh.records.push_back(data);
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
    return cursor == size && !mesh.records.empty();
}

// The meshes' memory, in large pages: a frame visits hundreds of them, each on a page of its own otherwise.
class MeshMemory {
public:
    // `bytes` for a mesh, or null when it is full.
    NativeMesh* allocate(uint32_t bytes) {
        const uint32_t lines = (bytes + kLine - 1) / kLine;
        if (lines < free_.size() && !free_[lines].empty()) {
            void* const at = free_[lines].back();
            free_[lines].pop_back();
            return new (at) NativeMesh();
        }
        if (!start_) {
            // Reserved here and given memory by the system as it is used.
            void* const area = mmap(nullptr, kBytes + kLargePage, PROT_READ | PROT_WRITE,
                                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
            if (area == MAP_FAILED) return nullptr;
            start_ = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(area) + kLargePage - 1) & ~(kLargePage - 1));
            madvise(start_, kBytes, MADV_HUGEPAGE);
        }
        if (kBytes - used_ < lines * kLine) return nullptr;
        void* const at = start_ + used_;
        used_ += lines * kLine;
        return new (at) NativeMesh();
    }
    // The mesh is not used any more, except by lists built in RAM that were not sent yet: they are sent within the
    // frame, so its memory waits for many more to be released before it is used again.
    void release(NativeMesh* mesh) {
        mesh->address = 0;
        NativeMesh*& waiting = waiting_[next_++ % kWaiting];
        if (waiting) {
            const uint32_t lines = (waiting->bytes + kLine - 1) / kLine;
            if (free_.size() <= lines) free_.resize(lines + 1);
            free_[lines].push_back(waiting);
        }
        waiting = mesh;
    }

private:
    static constexpr size_t kLine = 64, kLargePage = 2u << 20, kBytes = 64u << 20, kWaiting = 4096;
    uint8_t* start_ = nullptr;
    size_t used_ = 0;
    std::vector<std::vector<void*>> free_;   // by size in lines
    NativeMesh* waiting_[kWaiting] = {};
    size_t next_ = 0;
};
MeshMemory g_memory;

// Makes the mesh from its body, or one that says it does not have the usual form. Null when there is no memory left.
NativeMesh* make_mesh(const std::vector<uint8_t>& body) {
    static Collected from;   // storage reused
    const bool usual = read_body(body, from);
    if (!usual) from = Collected();
    const auto aligned = [](size_t bytes) { return static_cast<uint32_t>((bytes + 15) & ~size_t{15}); };
    const size_t groups = (from.records.size() + 3) / 4;
    const uint32_t trianglesAt = aligned(sizeof(NativeMesh) + from.blocks.size() * sizeof(NativeMesh::Block));
    const uint32_t verticesAt = aligned(trianglesAt + from.triangles.size() * sizeof(render::MeshTriangle));
    const uint32_t bytes = static_cast<uint32_t>(verticesAt + groups * sizeof(NativeMesh::Vertices));
    NativeMesh* const mesh = g_memory.allocate(bytes);
    if (!mesh) return nullptr;
    mesh->bytes = bytes;
    mesh->vertexCount = static_cast<uint32_t>(from.records.size());
    mesh->blockCount = static_cast<uint32_t>(from.blocks.size());
    mesh->trianglesAt = trianglesAt;
    mesh->verticesAt = verticesAt;
    if (!usual) return mesh;
    uint8_t* const start = reinterpret_cast<uint8_t*>(mesh);
    std::memcpy(start + sizeof(NativeMesh), from.blocks.data(), from.blocks.size() * sizeof(NativeMesh::Block));
    if (!from.triangles.empty())
        std::memcpy(start + trianglesAt, from.triangles.data(), from.triangles.size() * sizeof(render::MeshTriangle));
    auto* const vertices = reinterpret_cast<NativeMesh::Vertices*>(start + verticesAt);
    for (size_t i = 0; i < groups * 4; ++i) {
        float f[8];
        std::memcpy(f, &body[from.records[std::min(i, from.records.size() - 1)]], sizeof f);
        NativeMesh::Vertices& v = vertices[i / 4];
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
    return mesh;
}

struct Entry {
    std::vector<uint8_t> source;   // the mesh's body as it was when `mesh` was made
    NativeMesh* mesh = nullptr;
    bool unannounced = false;      // it once changed without notice: compared every time since
};
std::map<uint32_t, Entry> g_entries;   // by address in RAM
uint32_t g_largestBody = 0;            // of all the entries there have been: how far back a search must begin
uint32_t g_load = 1;
NativeMesh* g_previous = nullptr;      // the mesh asked for last

// Compares the entry with the game's memory and makes the mesh again if it differs.
NativeMesh* refresh(uint32_t at, const uint8_t* body, uint32_t size, bool alwaysCompare) {
    constexpr uint32_t kUsesUnchecked = 32;
    Entry& entry = g_entries[at];
    if (!entry.mesh || entry.source.size() != size || std::memcmp(entry.source.data(), body, size) != 0) {
        if (entry.mesh) {
            if (entry.mesh->load == g_load) {
                entry.unannounced = true;
                if (alwaysCompare) std::fprintf(stderr, "[mesh] %08X changed without notice\n", at);
            }
            if (g_previous == entry.mesh) g_previous = nullptr;
            g_memory.release(entry.mesh);
        }
        entry.source.assign(body, body + size);
        g_largestBody = std::max(g_largestBody, size);
        entry.mesh = make_mesh(entry.source);
        if (!entry.mesh) return nullptr;
        entry.mesh->address = at;
    }
    entry.mesh->load = g_load;
    entry.mesh->usesLeft = entry.unannounced ? 0 : kUsesUnchecked + (at >> 4) % kUsesUnchecked;   // not all at once
    return entry.mesh;
}

// The disc drive filled this stretch: what was there is gone.
void disc_data_arrived(uint32_t address, uint32_t bytes);

}  // namespace

const NativeMesh* native_mesh_at(uint32_t address) {
    static const bool alwaysCompare = std::getenv("VS2_MESH_CHECK") != nullptr;
    if (!is_ram(address)) return nullptr;
    const uint32_t at = address & kRamMask;
    // The game draws much the same meshes in the same order every frame.
    NativeMesh* mesh = g_previous ? g_previous->next : nullptr;
    if (!mesh || mesh->address != at) {
        static NativeMesh* recent[8192];
        NativeMesh*& slot = recent[((at >> 3) ^ (at >> 15)) % 8192];
        if (!slot || slot->address != at) {
            const auto found = g_entries.find(at);
            slot = found == g_entries.end() ? nullptr : found->second.mesh;
        }
        mesh = slot;
    }
    if (!mesh || mesh->load != g_load || mesh->usesLeft == 0 || alwaysCompare) {
        const uint32_t size = load<uint32_t>(address + kBodySizeOffset);
        if (size == 0 || size > kMaxBody || size % 4 != 0 || at + kBodyOffset + size > kRamBytes) return nullptr;
        mesh = refresh(at, g_ram + at + kBodyOffset, size, alwaysCompare);
        if (!mesh) return nullptr;
    } else {
        --mesh->usesLeft;
    }
    if (g_previous) g_previous->next = mesh;
    g_previous = mesh;
    if (const char* const following = reinterpret_cast<const char*>(mesh->next)) {
        _mm_prefetch(following, _MM_HINT_T0);
        _mm_prefetch(following + 64, _MM_HINT_T0);
        _mm_prefetch(following + 128, _MM_HINT_T0);
    }
    return mesh->vertexCount != 0 ? mesh : nullptr;
}

namespace {

// Calls `f` with every entry whose mesh has some of the bytes.
template <typename F>
void for_entries_at(uint32_t address, uint32_t bytes, F f) {
    const uint32_t begin = address & kRamMask, end = begin + bytes;
    const uint32_t reach = g_largestBody + kBodyOffset;
    auto it = g_entries.lower_bound(begin < reach ? 0 : begin - reach);
    while (it != g_entries.end() && it->first < end) {
        const auto entry = it++;
        if (entry->first + kBodyOffset + entry->second.source.size() > begin) f(entry);
    }
}

void disc_data_arrived(uint32_t address, uint32_t bytes) {
    for_entries_at(address, bytes, [](auto entry) {
        if (NativeMesh* const mesh = entry->second.mesh) {
            if (g_previous == mesh) g_previous = nullptr;
            g_memory.release(mesh);
        }
        g_entries.erase(entry);
    });
}
[[maybe_unused]] const bool g_registered = (g_discDataArrived = disc_data_arrived, true);

}  // namespace

void native_meshes_written(uint32_t address, uint32_t bytes) {
    for_entries_at(address, bytes, [](auto entry) {
        if (entry->second.mesh) entry->second.mesh->load = 0;
    });
}

void native_meshes_loaded() { ++g_load; }

}  // namespace vs2::game::gfx
