// Tile Accelerator FIFO: tracks parameter sizes (so list-end interrupts fire at the right place) and hands every
// block to the frame decoder of the context the lists are being built in.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>
#include "dc.h"
#include "registers.h"
#include "ta.h"

namespace vs2 {

static bool g_open = false;
static GeometryDecoder* g_context = nullptr;   // the one the lists go to
static int listType = -1;
static int vertBytes = 32;
static bool need2nd = false;

// Main RAM is reached through several mirrors (cached 0x8C.., uncached 0xAC..): lists are known by physical address.
static constexpr uint32_t kPhysicalMask = 0x1FFFFFFF;

// VS2_TA_STATS=1 prints at exit how many parameters of each kind the game handed over.
static struct NativeStats {
    uint64_t direct = 0, buffered = 0, vertices = 0, headers = 0, triangles = 0, vertices64 = 0, framing = 0;
    uint64_t lists = 0, unopened = 0, sent = 0;
    std::unordered_map<uint32_t, uint64_t> words;   // blocks that came as bytes, by parameter control word
    ~NativeStats() {
        if (!std::getenv("VS2_TA_STATS")) return;
        const auto n = [](uint64_t v) { return static_cast<unsigned long long>(v); };
        std::fprintf(stderr,
                     "[ta] sprites: %llu direct, %llu in lists; %llu vertices, %llu headers, %llu volume triangles, %llu "
                     "coloured 64-byte vertices, %llu framing parameters; lists built in RAM: %llu started (%llu at an "
                     "address not seen before), %llu sent\n",
                     n(direct), n(buffered), n(vertices), n(headers), n(triangles), n(vertices64), n(framing), n(lists),
                     n(unopened), n(sent));
        for (const auto& [word, count] : words) std::fprintf(stderr, "[ta] as bytes: control word %08X: %llu\n", word, n(count));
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
    // Sessions that run originals: these write their lists as bytes, so all lists are.
    static const bool originals = std::getenv("VS2_CHECK_REWRITES") || std::getenv("VS2_DISABLE_REWRITES");
    return !originals && !g_hwWriteLog && !g_hwWritesSuppressed;
}

void ta_native_header_direct(const TaHeader& header) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    // What ta_write_block makes of a polygon header's first block.
    if (listType < 0) listType = (header.control >> 24) & 7;
    vertBytes = (listType == 1 || listType == 3) ? 64 : vertex_size_for(header.control);
    need2nd = false;
    ta_geometry_header(*g_context, header);
    ++g_nativeStats.headers;
}

void ta_native_triangle_direct(const TaTriangle& triangle) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_triangle(*g_context, triangle);
    ++g_nativeStats.triangles;
}

void ta_native_vertex64_direct(const TaVertex64& vertex) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_vertex64(*g_context, vertex);
    ++g_nativeStats.vertices64;
}

void ta_native_vertex_direct(const TaVertex& vertex) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_vertex(*g_context, vertex);
    ++g_nativeStats.vertices;
}

void ta_native_vertices_direct(const TaVertex* vertices, uint32_t count) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_vertices(*g_context, vertices, count);
    g_nativeStats.vertices += count;
}

TaMeshSpace ta_native_mesh_space(uint32_t count) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    g_nativeStats.vertices += count;
    return ta_geometry_mesh_space(*g_context, count);
}

void ta_native_mesh_dropped(uint32_t first) { ta_geometry_mesh_dropped(*g_context, first); }

void ta_native_mesh_triangles(uint32_t first, const render::MeshTriangle* triangles, uint32_t count, float nearest) {
    ta_geometry_mesh_triangles(*g_context, first, triangles, count, nearest);
}

const render::Vertex& ta_native_mesh_vertex(uint32_t position) { return ta_geometry_mesh_vertex(*g_context, position); }

void ta_native_sprite_direct(const TaSprite& sprite) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    // What ta_write_block makes of a sprite header followed by its vertex.
    if (listType < 0) listType = (sprite.control >> 24) & 7;
    vertBytes = 64;
    need2nd = false;
    ta_geometry_sprite(*g_context, sprite);
    ++g_nativeStats.direct;
}

void ta_native_sprite_vertex_direct(const TaSprite& sprite) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_sprite_vertex(*g_context, sprite);
    ++g_nativeStats.framing;
}

void ta_native_end_of_list_direct() {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    ta_geometry_end_of_list(*g_context);
    end_of_list();
    ++g_nativeStats.framing;
}

void ta_native_user_clip_direct() {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    need2nd = false;
    ++g_nativeStats.framing;
}

// --- Lists built in RAM ---------------------------------------------------------------------------------------

// The game builds some of its lists in its own memory during the frame and sends them all at the end. It still counts the
// bytes and passes the addresses, which say which list a parameter belongs to; the geometry is kept here, already as
// triangles. Nothing is written to the memory itself.
namespace {
struct RamList {
    uint32_t start = 0, end = 0;   // the addresses it takes so far
    GeometryDecoder* geometry = nullptr;
    int type = -1;                 // the list type its first header names
    bool closed = false;           // its end was written
    bool sent = false;             // nothing left to draw
    bool hasOpening = false;       // `opening` is the header at its start, written once and sent with every frame
    TaHeader opening{};
};
std::vector<RamList> g_ramLists;
RamList* g_lastList = nullptr;   // the one used last: nearly every parameter goes on with it

void list_header(RamList& list, const TaHeader& header) {
    if (list.type < 0) list.type = (header.control >> 24) & 7;
    ta_geometry_header(*list.geometry, header);
}

void begin_list(RamList& list) {
    ++g_nativeStats.lists;
    list.end = list.start;
    list.type = -1;
    list.closed = list.sent = false;
    ta_geometry_begin_list(*list.geometry, g_open ? g_context : nullptr);
    if (list.hasOpening) {
        list_header(list, list.opening);
        list.end += 32;
    }
}

RamList& new_list(uint32_t start) {
    g_lastList = nullptr;   // the vector may move
    RamList& list = g_ramLists.emplace_back();
    list.start = start;
    list.geometry = ta_geometry_new_list();
    return list;
}

RamList& list_at(uint32_t address) {
    if (g_lastList && g_lastList->end == address && !g_lastList->sent) return *g_lastList;
    for (RamList& list : g_ramLists)
        if (list.end == address && !list.sent) return *(g_lastList = &list);
    // Not the end of any: a list starts over.
    for (RamList& list : g_ramLists)
        if (list.start + (list.hasOpening ? 32 : 0) == address) {
            begin_list(list);
            return *(g_lastList = &list);
        }
    ++g_nativeStats.unopened;
    RamList& list = new_list(address);
    begin_list(list);
    return *(g_lastList = &list);
}

// The geometry of the list that goes on at `address`, where the next parameter takes `blocks` blocks.
GeometryDecoder& extend_list(uint32_t address, uint32_t blocks) {
    RamList& list = list_at(address & kPhysicalMask);
    list.end += blocks * 32;
    return *list.geometry;
}
}  // namespace

void ta_native_list_header(uint32_t address, const TaHeader& header) {
    RamList& list = list_at(address & kPhysicalMask);
    list.end += header.hasFace ? 64 : 32;
    list_header(list, header);
    ++g_nativeStats.headers;
}

void ta_native_list_vertex(uint32_t address, const TaVertex& vertex) {
    ta_geometry_vertex(extend_list(address, 1), vertex);
    ++g_nativeStats.vertices;
}

void ta_native_list_vertices(uint32_t address, const TaVertex* vertices, uint32_t count) {
    ta_geometry_vertices(extend_list(address, count), vertices, count);
    g_nativeStats.vertices += count;
}

TaMeshSpace ta_native_list_mesh_space(uint32_t address, uint32_t count) {
    g_nativeStats.vertices += count;
    return ta_geometry_mesh_space(extend_list(address, 0), count);
}

void ta_native_list_mesh_dropped(uint32_t address, uint32_t first) {
    ta_geometry_mesh_dropped(extend_list(address, 0), first);
}

void ta_native_list_mesh_triangles(uint32_t address, uint32_t first, const render::MeshTriangle* triangles, uint32_t count,
                                   float nearest, uint32_t blocks) {
    ta_geometry_mesh_triangles(extend_list(address, blocks), first, triangles, count, nearest);
}

const render::Vertex& ta_native_list_mesh_vertex(uint32_t address, uint32_t position) {
    return ta_geometry_mesh_vertex(extend_list(address, 0), position);
}

void ta_native_list_sprite(uint32_t address, const TaSprite& sprite) {
    RamList& list = list_at(address & kPhysicalMask);
    list.end += kTaSpriteBlocks * 32;
    if (list.type < 0) list.type = (sprite.control >> 24) & 7;
    ta_geometry_sprite(*list.geometry, sprite);
    ++g_nativeStats.buffered;
}

void ta_native_list_vertex64(uint32_t address, const TaVertex64& vertex) {
    ta_geometry_vertex64(extend_list(address, 2), vertex);
    ++g_nativeStats.vertices64;
}

void ta_native_list_triangle(uint32_t address, const TaTriangle& triangle) {
    ta_geometry_triangle(extend_list(address, 2), triangle);
    ++g_nativeStats.triangles;
}

void ta_native_list_drop_triangle(uint32_t address) {
    RamList& list = list_at(address & kPhysicalMask);
    list.end -= 64;
    ta_geometry_drop_triangle(*list.geometry);
}

// A header without geometry leaves no trace in the frame; the next one replaces it.
void ta_native_list_drop_header(uint32_t address) { list_at(address & kPhysicalMask).end -= 32; }

void ta_native_list_sprite_vertex(uint32_t address, const TaSprite& sprite) {
    ta_geometry_sprite_vertex(extend_list(address, 2), sprite);
    ++g_nativeStats.framing;
}

void ta_native_list_end_of_list(uint32_t address) {
    RamList& list = list_at(address & kPhysicalMask);
    list.end += 32;
    list.closed = true;
    ta_geometry_end_of_list(*list.geometry);
    ++g_nativeStats.framing;
}

void ta_native_list_user_clip(uint32_t address) {
    extend_list(address, 1);
    ++g_nativeStats.framing;
}

void ta_native_static_header(uint32_t address, const TaHeader& header) {
    address &= kPhysicalMask;
    const auto known = std::find_if(g_ramLists.begin(), g_ramLists.end(), [=](const RamList& l) { return l.start == address; });
    RamList& list = known != g_ramLists.end() ? *known : new_list(address);
    list.hasOpening = true;
    list.opening = header;
    begin_list(list);
    ++g_nativeStats.framing;
}

uint32_t ta_send_list(uint32_t address) {
    address &= kPhysicalMask;
    for (RamList& list : g_ramLists) {
        if (list.start != address || list.end == address) continue;
        if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
        if (!list.sent) ta_geometry_append_list(*g_context, *list.geometry);
        list.sent = true;
        if (listType < 0) listType = list.type;
        need2nd = false;
        if (list.closed) end_of_list();
        ++g_nativeStats.sent;
        return list.end - list.start;
    }
    return 0;
}

void ta_list_init(uint32_t ispBase, uint32_t) {
    // What was built and not sent yet has its vertices in the frame that may start over here.
    for (RamList& list : g_ramLists)
        if (!list.sent) ta_geometry_detach_list(*list.geometry);
    g_context = &ta_geometry_of_context(ta_context_key(ispBase));
    g_open = true;
    ta_geometry_open(*g_context);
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

// A block as the console's bytes: only the checker's runs send them. The lists are followed (their ends raise
// interrupts), but nothing is drawn.
void ta_write_block(const uint8_t* p) {
    if (!g_open) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    if (need2nd) {
        need2nd = false;
        return;
    }
    uint32_t pcw;
    std::memcpy(&pcw, p, 4);
    ++g_nativeStats.words[pcw];
    switch (pcw >> 29) {
        case 0:                                   // end of list
            ta_geometry_end_of_list(*g_context);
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
