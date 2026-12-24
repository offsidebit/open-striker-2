// Tile Accelerator FIFO: tracks parameter sizes (so list-end interrupts fire at the right place) and hands every
// block to the frame decoder of the context the lists are being built in.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>
#include "dc.h"
#include "frame.h"
#include "registers.h"
#include "ta.h"
#include "uninitialized_vector.h"

namespace vs2 {

static bool g_open = false;
static uint32_t g_key = 0;   // the context the lists go to
static int listType = -1;
static int vertBytes = 32;
static bool need2nd = false;

// Main RAM is reached through several mirrors (cached 0x8C.., uncached 0xAC..): lists are keyed by physical address.
static constexpr uint32_t kPhysicalMask = 0x1FFFFFFF;

// Coverage of the native submission path (VS2_TA_STATS=1 prints it at exit): how many parameters of each kind the
// game handed over as values, and every block that still reached the byte decoder (by parameter type and list, and
// by parameter control word, which tells the producer apart).
static struct NativeStats {
    uint64_t direct = 0, buffered = 0, applied = 0, stale = 0, vertices = 0, headers = 0, runs = 0, triangles = 0,
             vertices64 = 0, framing = 0, staticHeaders = 0;
    uint64_t bytes[8][8] = {};   // blocks still decoded from bytes: [parameter type][list type, 7 = none yet]
    std::unordered_map<uint32_t, uint64_t> words;   // the same blocks by parameter control word (not 64-byte halves)
    ~NativeStats() {
        if (std::getenv("VS2_TA_STATS"))
            std::fprintf(
                stderr,
                "[ta] native sprites: %llu direct, %llu buffered (%llu applied, %llu stale), %llu native "
                "vertices, %llu native headers, %llu RAM runs, %llu volume triangles, %llu coloured 64-byte vertices, "
                "%llu framing parameters, %llu list-start headers applied\n",
                (unsigned long long)direct, (unsigned long long)buffered, (unsigned long long)applied,
                (unsigned long long)stale, (unsigned long long)vertices, (unsigned long long)headers,
                (unsigned long long)runs, (unsigned long long)triangles, (unsigned long long)vertices64,
                (unsigned long long)framing, (unsigned long long)staticHeaders);
        if (std::getenv("VS2_TA_STATS"))
            for (int t = 0; t < 8; ++t)
                for (int l = 0; l < 8; ++l)
                    if (bytes[t][l])
                        std::fprintf(stderr, "[ta] decoded from bytes: parameter type %d, list %d: %llu blocks\n", t, l,
                                     (unsigned long long)bytes[t][l]);
        if (std::getenv("VS2_TA_STATS"))
            for (const auto& [word, count] : words)
                std::fprintf(stderr, "[ta] decoded from bytes: control word %08X: %llu\n", word,
                             (unsigned long long)count);
    }
} g_nativeStats;

static int vertex_size_for(uint32_t pcw);

// What the end of a list does to the TA's tracking: the list's end-of-list interrupt, and the next header starts a
// new list.
static void end_of_list() {
    if (listType >= 0) {
        static const int bit[8] = {7, 8, 9, 10, 21, 21, 21, 21};
        holly_raise_nrm(bit[listType & 7]);
    }
    listType = -1;
}

extern uint32_t g_qacr[2];
extern std::vector<uint32_t>* g_hwWriteLog;
extern bool g_hwWritesSuppressed;

uint32_t ta_queue_destination(uint32_t queueAddress) {
    return ((g_qacr[(queueAddress >> 5) & 1] & 0x1C) << 24) | (queueAddress & 0x03FFFFE0);
}

bool ta_native_enabled() {
    static const bool disabled = std::getenv("VS2_NO_NATIVE_SUBMIT") != nullptr;
    return !disabled && !g_hwWriteLog && !g_hwWritesSuppressed;
}

void ta_native_header_direct(const TaHeader& header) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    // What ta_write_block makes of a polygon header's first block.
    if (listType < 0) listType = (header.control >> 24) & 7;
    vertBytes = (listType == 1 || listType == 3) ? 64 : vertex_size_for(header.control);
    need2nd = false;
    ta_stream_native_header(g_key, header);
    ++g_nativeStats.headers;
}

void ta_native_triangle_direct(const TaTriangle& triangle) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_triangle(g_key, triangle);
    ++g_nativeStats.triangles;
}

void ta_native_vertex64_direct(const TaVertex64& vertex) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_vertex64(g_key, vertex);
    ++g_nativeStats.vertices64;
}

void ta_native_vertex_direct(const TaVertex& vertex) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_vertex(g_key, vertex);
    ++g_nativeStats.vertices;
}

void ta_native_vertices_direct(const TaVertex* vertices, uint32_t count) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_vertices(g_key, vertices, count);
    g_nativeStats.vertices += count;
}

TaMeshSpace ta_native_mesh_space(uint32_t count) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    g_nativeStats.vertices += count;
    return ta_stream_mesh_space(g_key, count);
}

void ta_native_mesh_dropped(uint32_t first) { ta_stream_mesh_dropped(g_key, first); }

void ta_native_mesh_triangles(uint32_t first, const render::MeshTriangle* triangles, uint32_t count, float nearest) {
    ta_stream_mesh_triangles(g_key, first, triangles, count, nearest);
}

const render::Vertex& ta_native_mesh_vertex(uint32_t position) { return ta_stream_mesh_vertex(g_key, position); }

void ta_native_sprite_direct(const TaSprite& sprite) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    // What ta_write_block makes of a sprite header followed by its vertex.
    if (listType < 0) listType = (sprite.control >> 24) & 7;
    vertBytes = 64;
    need2nd = false;
    ta_stream_native_sprite(g_key, sprite);
    ++g_nativeStats.direct;
}

void ta_native_sprite_vertex_direct(const TaSprite& sprite) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_sprite_vertex(g_key, sprite);
    ++g_nativeStats.framing;
}

void ta_native_end_of_list_direct() {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_stream_native_end_of_list(g_key);
    end_of_list();
    ++g_nativeStats.framing;
}

void ta_native_user_clip_direct() {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    need2nd = false;
    ++g_nativeStats.framing;
}

// --- Runs of native parameters in RAM lists -------------------------------------------------------------------

namespace {

// A run keeps its parameters by kind, in the order they were submitted: `groups` says which vector the next ones come
// from, and how many of them follow each other.
enum class Kind : uint8_t { Header, Vertex, Triangle, Sprite, Vertex64, SpriteVertex, EndOfList, Ignored, Mesh };
struct Group {
    Kind kind;
    uint32_t count;
};
struct NativeRun {
    uint32_t blocks = 0;
    uint64_t generation = 0;
    std::vector<Group> groups;
    std::vector<TaHeader> headers;
    UninitializedVector<TaVertex> vertices;
    std::vector<TaTriangle> triangles;
    std::vector<TaSprite> sprites;   // Sprite and SpriteVertex
    std::vector<TaVertex64> vertices64;
    std::vector<TaMeshPart> meshes;   // their vertices are in the frame of the context open when they were added ...
    std::vector<std::vector<render::Vertex>> kept;   // ... or here, one entry per part, once another frame was started

    void add(Kind kind, uint32_t count = 1) {
        if (!groups.empty() && groups.back().kind == kind)
            groups.back().count += count;
        else
            groups.push_back({kind, count});
    }
};
constexpr uint32_t kMarkerMagic = 0x4E415456;   // "NATV": the marker block's first word
std::unordered_map<uint32_t, NativeRun> g_runs;   // by id; the elements never move
struct OpenRun {
    uint32_t end = 0;
    NativeRun* run = nullptr;
};
OpenRun g_openRuns[8];   // runs that can still grow: where the next parameter must start, and which run
unsigned g_nextOpenRun = 0;
OpenRun* g_lastOpen = nullptr;   // the one used last: nearly every parameter continues it
uint32_t g_runCounter = 0;
uint64_t g_listInits = 0;
// Storage of applied runs, kept for the next ones: the game rebuilds its lists every frame, and a run that starts
// with the capacity a run had before does not regrow (and copy) its vectors parameter by parameter.
std::vector<NativeRun> g_spareRuns;

// Takes the run out of the table, keeping its vectors' storage.
std::unordered_map<uint32_t, NativeRun>::iterator erase_run(std::unordered_map<uint32_t, NativeRun>::iterator it) {
    NativeRun& run = it->second;
    if (g_spareRuns.size() < 256) {
        run.groups.clear();
        run.headers.clear();
        run.vertices.clear();
        run.triangles.clear();
        run.sprites.clear();
        run.vertices64.clear();
        run.meshes.clear();
        run.kept.clear();
        run.blocks = 0;
        g_spareRuns.push_back(std::move(run));
    }
    return g_runs.erase(it);
}

// The run a parameter at `address` continues, or a new one; `open` is the entry that tracks where it can grow.
NativeRun& run_for(uint32_t address, OpenRun*& open) {
    if (g_lastOpen && g_lastOpen->run && g_lastOpen->end == address) {
        open = g_lastOpen;
        return *open->run;
    }
    for (OpenRun& candidate : g_openRuns)
        if (candidate.run && candidate.end == address) {
            open = g_lastOpen = &candidate;
            return *candidate.run;
        }
    // A new run: its marker takes the first block.
    const uint32_t id = ++g_runCounter;
    NativeRun& run = g_runs[id];
    if (!g_spareRuns.empty()) {
        run = std::move(g_spareRuns.back());   // empty vectors with storage; blocks 0
        g_spareRuns.pop_back();
    }
    run.generation = g_listInits;
    uint32_t marker[8] = {kMarkerMagic, id};
    std::memcpy(g_ram + (address & 0xFFFFFF), marker, sizeof marker);
    open = g_lastOpen = &g_openRuns[g_nextOpenRun++ % 8];
    open->run = &run;
    return run;
}

// The blocks the run's last parameter, of kind `tail`, takes.
uint32_t blocks_of(const NativeRun& run, Kind tail) {
    switch (tail) {
        case Kind::Header: return run.headers.back().hasFace ? 2 : 1;
        case Kind::Sprite: return kTaSpriteBlocks;
        case Kind::Triangle:
        case Kind::Vertex64:
        case Kind::SpriteVertex: return 2;
        case Kind::Mesh: return run.meshes.back().blocks;
        case Kind::Vertex:
        case Kind::EndOfList:
        case Kind::Ignored: return 1;
    }
    return 1;
}

// A run leaves the table (applied, or too old): it can no longer grow.
void forget_run(const NativeRun* run) {
    for (OpenRun& open : g_openRuns)
        if (open.run == run) open.run = nullptr;
}

// A parameter that carries no value (end of list, user tile clip).
void append_mark(uint32_t address, Kind kind) {
    OpenRun* open = nullptr;
    NativeRun& run = run_for(address, open);
    run.add(kind);
    run.blocks += 1;
    open->end = address + 32;
}

template <typename T, typename List>
void append(uint32_t address, Kind kind, List NativeRun::* list, const T& parameter, uint32_t blocks) {
    OpenRun* open = nullptr;
    NativeRun& run = run_for(address, open);
    run.add(kind);
    (run.*list).push_back(parameter);
    run.blocks += blocks;
    open->end = address + blocks * 32;
}

}  // namespace

void ta_native_run_header(uint32_t address, const TaHeader& header) {
    append(address & kPhysicalMask, Kind::Header, &NativeRun::headers, header, header.hasFace ? 2 : 1);
    ++g_nativeStats.headers;
}

void ta_native_run_vertex(uint32_t address, const TaVertex& vertex) {
    append(address & kPhysicalMask, Kind::Vertex, &NativeRun::vertices, vertex, 1);
    ++g_nativeStats.vertices;
}

void ta_native_run_vertices(uint32_t address, const TaVertex* vertices, uint32_t count) {
    address &= kPhysicalMask;
    OpenRun* open = nullptr;
    NativeRun& run = run_for(address, open);
    run.add(Kind::Vertex, count);
    run.vertices.insert(run.vertices.end(), vertices, vertices + count);
    run.blocks += count;
    open->end = address + count * 32;
    g_nativeStats.vertices += count;
}

TaVertex* ta_native_run_vertex_space(uint32_t address, uint32_t count) {
    if (!g_lastOpen || !g_lastOpen->run || g_lastOpen->end != (address & kPhysicalMask)) return nullptr;
    auto& vertices = g_lastOpen->run->vertices;
    const size_t used = vertices.size();
    if (vertices.capacity() < used + count) vertices.reserve(std::max(used + count, 2 * vertices.capacity()));
    return vertices.data() + used;
}

void ta_native_run_vertices_written(uint32_t address, uint32_t count) {
    NativeRun& run = *g_lastOpen->run;
    run.add(Kind::Vertex, count);
    run.vertices.resize(run.vertices.size() + count);   // leaves what was written there
    run.blocks += count;
    g_lastOpen->end = (address & kPhysicalMask) + count * 32;
    g_nativeStats.vertices += count;
}

TaMeshSpace ta_native_run_mesh_space(uint32_t count, const TaHeader& header) {
    if (!g_open) return {};
    return ta_stream_mesh_space(g_key, count, header);
}

void ta_native_run_mesh(uint32_t address, const TaMeshPart& part) {
    append(address & kPhysicalMask, Kind::Mesh, &NativeRun::meshes, part, part.blocks);
    g_nativeStats.vertices += part.vertices;
}

void ta_native_run_sprite(uint32_t address, const TaSprite& sprite) {
    append(address & kPhysicalMask, Kind::Sprite, &NativeRun::sprites, sprite, kTaSpriteBlocks);
    ++g_nativeStats.buffered;
}

void ta_native_run_vertex64(uint32_t address, const TaVertex64& vertex) {
    append(address & kPhysicalMask, Kind::Vertex64, &NativeRun::vertices64, vertex, 2);
    ++g_nativeStats.vertices64;
}

void ta_native_run_triangle(uint32_t address, const TaTriangle& triangle) {
    append(address & kPhysicalMask, Kind::Triangle, &NativeRun::triangles, triangle, 2);
    ++g_nativeStats.triangles;
}

void ta_native_run_sprite_vertex(uint32_t address, const TaSprite& sprite) {
    append(address & kPhysicalMask, Kind::SpriteVertex, &NativeRun::sprites, sprite, 2);
    ++g_nativeStats.framing;
}

void ta_native_run_end_of_list(uint32_t address) {
    append_mark(address & kPhysicalMask, Kind::EndOfList);
    ++g_nativeStats.framing;
}

void ta_native_run_user_clip(uint32_t address) {
    append_mark(address & kPhysicalMask, Kind::Ignored);
    ++g_nativeStats.framing;
}

bool ta_native_run_retract(uint32_t address, uint32_t blocks) {
    address &= kPhysicalMask;
    for (OpenRun& open : g_openRuns) {
        if (!open.run || open.end != address) continue;
        NativeRun& run = *open.run;
        uint32_t taken = 0;
        while (taken < blocks && (run.groups.size() > 1 || run.groups.back().count > 1)) {   // the first block is the marker's
            const Kind tail = run.groups.back().kind;
            const uint32_t size = blocks_of(run, tail);
            if (taken + size > blocks) return false;
            switch (tail) {
                case Kind::Header: run.headers.pop_back(); break;
                case Kind::Vertex: run.vertices.pop_back(); break;
                case Kind::Triangle: run.triangles.pop_back(); break;
                case Kind::Sprite:
                case Kind::SpriteVertex: run.sprites.pop_back(); break;
                case Kind::Vertex64: run.vertices64.pop_back(); break;
                case Kind::Mesh: run.meshes.pop_back(); break;
                case Kind::EndOfList:
                case Kind::Ignored: break;
            }
            if (--run.groups.back().count == 0) run.groups.pop_back();
            taken += size;
        }
        if (taken != blocks) return false;
        run.blocks -= taken;
        open.end -= taken * 32;
        return true;
    }
    return false;
}

// Headers the game writes once at the start of a RAM list and the DMA sends with every frame of that list: kept
// until the game overwrites their block or places another one there.
namespace {
constexpr uint32_t kStaticMagic = 0x4E415453;   // "STAN": the block's first word
struct StaticHeader {
    uint32_t address;
    TaHeader header;
};
std::unordered_map<uint32_t, StaticHeader> g_staticHeaders;   // by id
std::unordered_map<uint32_t, uint32_t> g_staticAt;            // id by address
uint32_t g_staticCounter = 0;
}  // namespace

void ta_native_static_header(uint32_t address, const TaHeader& header) {
    address &= kPhysicalMask;
    if (const auto it = g_staticAt.find(address); it != g_staticAt.end()) g_staticHeaders.erase(it->second);
    const uint32_t id = ++g_staticCounter;
    g_staticHeaders[id] = {address, header};
    g_staticAt[address] = id;
    uint32_t marker[8] = {kStaticMagic, id};
    std::memcpy(g_ram + (address & 0xFFFFFF), marker, sizeof marker);
    ++g_nativeStats.framing;
}

uint32_t ta_dma_block(uint32_t address, const uint8_t* block) {
    uint32_t words[2];
    std::memcpy(words, block, 8);
    if (words[0] == kStaticMagic) {
        const auto it = g_staticHeaders.find(words[1]);
        if (it == g_staticHeaders.end() || it->second.address != (address & kPhysicalMask)) return 0;
        if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
        const TaHeader& h = it->second.header;
        if (listType < 0) listType = (h.control >> 24) & 7;
        vertBytes = (listType == 1 || listType == 3) ? 64 : vertex_size_for(h.control);
        need2nd = false;
        ta_stream_native_header(g_key, h);
        ++g_nativeStats.staticHeaders;
        return h.hasFace ? 2 : 1;
    }
    if (words[0] == kMarkerMagic) {
        const auto it = g_runs.find(words[1]);
        if (it == g_runs.end()) return 0;
        const NativeRun& run = it->second;
        if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
        size_t header = 0, vertex = 0, triangle = 0, sprite = 0, vertex64 = 0, mesh = 0;
        for (const Group& group : run.groups) {
            if (group.kind == Kind::Vertex) {
                ta_stream_native_vertices(g_key, &run.vertices[vertex], group.count);
                vertex += group.count;
                continue;
            }
            for (uint32_t i = 0; i < group.count; ++i) switch (group.kind) {
                case Kind::Sprite: {
                    const TaSprite& s = run.sprites[sprite++];
                    if (listType < 0) listType = (s.control >> 24) & 7;
                    vertBytes = 64;
                    need2nd = false;
                    ta_stream_native_sprite(g_key, s);
                    break;
                }
                case Kind::SpriteVertex: ta_stream_native_sprite_vertex(g_key, run.sprites[sprite++]); break;
                case Kind::EndOfList:
                    ta_stream_native_end_of_list(g_key);
                    end_of_list();
                    break;
                case Kind::Ignored: break;
                case Kind::Triangle: ta_stream_native_triangle(g_key, run.triangles[triangle++]); break;
                case Kind::Vertex64: ta_stream_native_vertex64(g_key, run.vertices64[vertex64++]); break;
                case Kind::Mesh: {
                    const TaMeshPart& part = run.meshes[mesh];
                    const uint32_t first = run.kept.empty() ? part.first
                                                            : ta_stream_add_vertices(g_key, run.kept[mesh].data(), part.vertices);
                    ta_stream_mesh_triangles(g_key, first, part.triangles, part.count, part.nearest);
                    ++mesh;
                    break;
                }
                case Kind::Vertex: break;   // above
                case Kind::Header: {
                    const TaHeader& h = run.headers[header++];
                    if (listType < 0) listType = (h.control >> 24) & 7;
                    vertBytes = (listType == 1 || listType == 3) ? 64 : vertex_size_for(h.control);
                    need2nd = false;
                    ta_stream_native_header(g_key, h);
                    break;
                }
            }
        }
        const uint32_t blocks = run.blocks;
        forget_run(&run);
        erase_run(it);
        ++g_nativeStats.runs;
        return blocks;
    }
    return 0;
}

void ta_list_init(uint32_t ispBase, uint32_t) {
    // Runs whose marker was overwritten are never applied: forget those from frames long gone.
    if (++g_listInits % 64 == 0)
        for (auto it = g_runs.begin(); it != g_runs.end();) {
            if (it->second.generation + 16 < g_listInits) {
                forget_run(&it->second);
                it = erase_run(it);
            } else {
                ++it;
            }
        }
    // The vertices of meshes whose list was not sent yet are in the frame that ends here.
    if (g_open)
        for (auto& [id, run] : g_runs)
            if (!run.meshes.empty() && run.kept.empty())
                for (const TaMeshPart& part : run.meshes) {
                    const render::Vertex* const vertices = &ta_stream_mesh_vertex(g_key, part.first);
                    run.kept.emplace_back(vertices, vertices + part.vertices);
                }
    g_key = ta_context_key(ispBase);
    g_open = true;
    ta_stream_open(g_key);
    listType = -1;
    need2nd = false;
}
void ta_list_cont() {
    listType = -1;
    need2nd = false;
}
uint32_t ta_next_opb() { return pvr_reg(reg::kPvrTaNextOpbInit); }

static int vertex_size_for(uint32_t pcw) {
    const bool tex = pcw & 8, uv16 = pcw & 1, vol = pcw & 0x40;
    const int col = (pcw >> 4) & 3;
    if (!vol) {
        if (!tex) return 32;
        if (col == 1) return 64;
        return 32;
    }
    if (!tex) return 32;
    (void)uv16;
    return 64;
}
static bool header_is_64(uint32_t pcw) {
    const bool vol = pcw & 0x40, offset = pcw & 4;
    const int col = (pcw >> 4) & 3;
    if (!vol) return col == 2 && offset;
    return col == 2;
}

void ta_write_block(const uint8_t* p) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    {
        uint32_t first;
        std::memcpy(&first, p, 4);
        ++g_nativeStats.bytes[first >> 29][listType < 0 ? 7 : listType & 7];
        ta_stream_block(g_key, p);
    }
    if (need2nd) {
        need2nd = false;
        return;
    }
    uint32_t pcw;
    std::memcpy(&pcw, p, 4);
    ++g_nativeStats.words[pcw];
    switch (pcw >> 29) {
        case 0:                                   // end of list
            end_of_list();
            break;
        case 1:
        case 2: break;                    // user tile clip / object list set
        case 4:                                   // polygon or modifier-volume header
            if (listType < 0) listType = (pcw >> 24) & 7;
            if (listType == 1 || listType == 3) {
                vertBytes = 64;
            } else {
                vertBytes = vertex_size_for(pcw);
                if (header_is_64(pcw)) need2nd = true;
            }
            break;
        case 5:                                   // sprite header
            if (listType < 0) listType = (pcw >> 24) & 7;
            vertBytes = 64;
            break;
        case 7:                                   // vertex
            if (vertBytes == 64) need2nd = true;
            break;
        default: note_unhandled("ta", pcw >> 29, pcw, 4, true);
    }
}

void ta_texture_write(uint32_t addr, const uint8_t* p, uint32_t len) {
    const bool path32 = (addr & 0x02000000) ? holly_sb(reg::kSbLmmode1) & 1 : holly_sb(reg::kSbLmmode0) & 1;
    for (uint32_t i = 0; i < len; ++i) {
        uint32_t off = (addr + i) & 0x7FFFFF;
        const uint32_t o = path32 ? vram32_to_64(off) : off;
        if ((i & 63) == 0 || ((o & 4095) == 0)) {
            ++g_vramPageGen[o >> 12];
            ++g_texEpoch;
        }
        g_vram[o] = p[i];
    }
}

}  // namespace vs2
