#pragma once
#include <cstdint>

namespace vs2 {

namespace render {
struct Vertex;
struct MeshTriangle;
}
struct TaHeader;
struct TaVertex;
struct TaTriangle;
struct TaVertex64;

// The consumer of the parameter stream: the frontend decodes each block into a native frame as it arrives
// (src/platform/ta_decoder.cpp); the headless build ignores it. A context is keyed by the parameter memory it
// stands for (ta_context_key of TA_ISP_BASE when lists start, of PARAM_BASE when it is rendered).
void ta_stream_open(uint32_t key);
void ta_stream_block(uint32_t key, const uint8_t* block);
inline uint32_t ta_context_key(uint32_t base) { return base & 0xF00000; }

// A sprite as the game computed it, handed to the decoder without going through the parameter bytes
// (src/game/gfx/sprite_draw.cpp). Its parameters are a polygon header block and a two-block sprite vertex.
struct TaSprite {
    uint32_t control, isp, tsp, texture;   // the polygon header's words
    uint32_t baseColour, offsetColour;     // packed ARGB
    float x[4], y[4], depth[3];            // corners A, B, C, D; D has no depth of its own
    uint32_t uv[3];                        // packed 16-bit u (high half) and v of corners A, B, C
};
constexpr uint32_t kTaSpriteBlocks = 3;    // 32 bytes of header and 64 of vertex
void ta_stream_native_sprite(uint32_t key, const TaSprite& sprite);
// The sprite goes to the TA FIFO now: it is applied at once and the three blocks that follow are not decoded again.
void ta_native_sprite_direct(const TaSprite& sprite);
// The sprite goes into a list built in RAM at `address` (see ta_native_run_header).
void ta_native_run_sprite(uint32_t address, const TaSprite& sprite);
// Another sprite vertex in the sprite polygon the last sprite opened (its header and colours stay): only the corners
// and texture coordinates of `sprite` are used. Two blocks.
void ta_stream_native_sprite_vertex(uint32_t key, const TaSprite& sprite);
void ta_native_sprite_vertex_direct(const TaSprite& sprite);
void ta_native_run_sprite_vertex(uint32_t address, const TaSprite& sprite);
// List framing as values: the end of a list (closes the strip, starts a new list, raises the list's end interrupt)
// and a user tile clip (the renderer ignores it; it only takes its block). One block each.
void ta_stream_native_end_of_list(uint32_t key);
void ta_native_end_of_list_direct();
void ta_native_run_end_of_list(uint32_t address);
void ta_native_user_clip_direct();
void ta_native_run_user_clip(uint32_t address);
// Called by the DMA before it sends the block `block` read from `address`. Returns how many blocks it covered when
// they were native (applied here, nothing to send), else 0.
uint32_t ta_dma_block(uint32_t address, const uint8_t* block);

// Parameters for a list that is built in main RAM and sent by DMA later. They are collected in runs, one per stretch
// of consecutive native parameters, and a one-block marker written at the run's first address stands for the whole
// run: the DMA applies the run when it reaches the marker, and ignores a run whose marker was overwritten (the list
// was reset). `address` is where the game's list pointer is when the parameter would have been written.
inline bool ta_ram_list(uint32_t listAddress) {
    const uint32_t destination = (((listAddress >> 24) & 0x1C) << 24) | (listAddress & 0x03FFFFE0);
    return destination >= 0x0C000000 && destination < 0x0D000000;
}
inline uint32_t ta_list_destination(uint32_t listAddress) {
    return (((listAddress >> 24) & 0x1C) << 24) | (listAddress & 0x03FFFFE0);
}
void ta_native_run_header(uint32_t address, const TaHeader& header);
// A header the game writes once at `address`, the start of a list in RAM, and sends with every frame of the list
// (kmiCopyDummyGlobalData): the DMA applies it each time it passes the block, until the game overwrites it.
void ta_native_static_header(uint32_t address, const TaHeader& header);
void ta_native_run_vertex(uint32_t address, const TaVertex& vertex);
void ta_native_run_vertices(uint32_t address, const TaVertex* vertices, uint32_t count);   // consecutive blocks
// Room for `count` vertices in the run that continues at `address`, to compute them in place; null when none does.
// They join the run with ta_native_run_vertices_written; until then the run is unchanged.
TaVertex* ta_native_run_vertex_space(uint32_t address, uint32_t count);
void ta_native_run_vertices_written(uint32_t address, uint32_t count);

// One vertex of a polygon as the model drawer computed it: the TA vertex parameter's words after the parameter
// control word (x, y, 1/w, u, v and two colour words, whose meaning depends on the polygon header).
struct TaVertex {
    float x, y, invW;
    uint32_t u, v, word6, word7;
    bool stripEnd;
};
// A polygon header as the model drawer computed it: the four words, and for a 64-byte header the face colour
// block (base colour, then offset colour, as floats).
struct TaHeader {
    uint32_t control, isp, tsp, texture;
    bool hasFace;
    float face[8];
};
// A block of vertices at once: one or more strips, the last one possibly still open.
void ta_stream_native_vertices(uint32_t key, const TaVertex* vertices, uint32_t count);
void ta_native_vertices_direct(const TaVertex* vertices, uint32_t count);
// A mesh for the context the TA FIFO goes to now: room for its vertices in the frame itself, for the game to compute
// them there, and then its triangles, for the polygon the last header opened (more headers may come in between). A
// vertex's colours are the polygon's times the vertex's intensities, clamped to 0..1 and rounded to bytes.
struct TaMeshSpace {
    render::Vertex* vertices = nullptr;   // valid until the next call; null when the polygon is not textured with intensities
    uint32_t first = 0;                   // their position in the frame
    float face[3], offset[3];             // red, green and blue: times the intensity, and times the offset intensity
    uint32_t faceAlpha, offsetAlpha;      // in the top byte of the colour word
    bool usesOffset;                      // the polygon shows the offset colour; else it must be 0, its alpha too
};
TaMeshSpace ta_native_mesh_space(uint32_t count);
// The same for a mesh of a list built in RAM; `header` is its first polygon header, which must have the face colours.
TaMeshSpace ta_native_run_mesh_space(uint32_t count, const TaHeader& header);
void ta_native_mesh_dropped(uint32_t first);   // instead of its triangles, right after ta_native_mesh_space
void ta_native_mesh_triangles(uint32_t first, const render::MeshTriangle* triangles, uint32_t count, float nearest);
// Some of its triangles as the next parameter of the run at `address`, instead of the `blocks` vertices the game writes
// there. They stay the caller's, unchanged until the list is sent.
struct TaMeshPart {
    uint32_t first, vertices;   // the mesh's vertices in the frame
    const render::MeshTriangle* triangles;
    uint32_t count;
    float nearest;
    uint32_t blocks;
};
void ta_native_run_mesh(uint32_t address, const TaMeshPart& part);
const render::Vertex& ta_native_mesh_vertex(uint32_t position);
TaMeshSpace ta_stream_mesh_space(uint32_t key, uint32_t count);
TaMeshSpace ta_stream_mesh_space(uint32_t key, uint32_t count, const TaHeader& header);
uint32_t ta_stream_add_vertices(uint32_t key, const render::Vertex* vertices, uint32_t count);
void ta_stream_mesh_dropped(uint32_t key, uint32_t first);
void ta_stream_mesh_triangles(uint32_t key, uint32_t first, const render::MeshTriangle* triangles, uint32_t count, float nearest);
const render::Vertex& ta_stream_mesh_vertex(uint32_t key, uint32_t position);
void ta_stream_native_header(uint32_t key, const TaHeader& header);
// The header goes to the TA FIFO now; the TA's list and parameter-size tracking sees it as if its blocks had passed.
void ta_native_header_direct(const TaHeader& header);
// Where a flush of the store-queue block at `queueAddress` lands with the QACR the game has set.
uint32_t ta_queue_destination(uint32_t queueAddress);
inline bool ta_fifo_destination(uint32_t destination) { return destination >= 0x10000000 && destination < 0x10800000; }
inline bool ta_ram_destination(uint32_t destination) { return destination >= 0x0C000000 && destination < 0x0D000000; }
// One triangle of a modifier volume: three corners as (x, y, 1/w).
struct TaTriangle {
    float corner[3][3];
};
void ta_stream_native_triangle(uint32_t key, const TaTriangle& triangle);
void ta_native_triangle_direct(const TaTriangle& triangle);
void ta_native_run_triangle(uint32_t address, const TaTriangle& triangle);
// The game overwrote the `blocks` blocks before `address` in a list built in RAM: take back the native parameters
// that were there (only whole parameters at the tail of the open run). Returns whether it could.
bool ta_native_run_retract(uint32_t address, uint32_t blocks);
// A 64-byte vertex (the polygon header's colour type is floating): the 32-byte vertex's words, then four colour
// floats (alpha, red, green, blue) and four offset colour floats.
struct TaVertex64 {
    float x, y, invW;
    uint32_t u, v;
    float colour[4];
    float offset[4];
    bool stripEnd;
};
void ta_stream_native_vertex64(uint32_t key, const TaVertex64& vertex);
void ta_native_vertex64_direct(const TaVertex64& vertex);
void ta_native_run_vertex64(uint32_t address, const TaVertex64& vertex);
void ta_stream_native_vertex(uint32_t key, const TaVertex& vertex);
// The vertex goes to the TA FIFO now (the polygon header was sent before it).
void ta_native_vertex_direct(const TaVertex& vertex);
// Whether native submission is in use: not while the rewrite checker replays a call (it compares the TA writes),
// and not with VS2_NO_NATIVE_SUBMIT set.
bool ta_native_enabled();
// Whether a list address (what the game keeps per list, whose top bits go to QACR) leads to the TA FIFO.
inline bool ta_fifo_list(uint32_t listAddress) {
    const uint32_t destination = (((listAddress >> 24) & 0x1C) << 24) | (listAddress & 0x03FFFFE0);
    return destination >= 0x10000000 && destination < 0x10800000;
}

void ta_list_init(uint32_t ispBase, uint32_t olBase);
void ta_list_cont();
uint32_t ta_next_opb();
uint32_t holly_sb(uint32_t a);
uint32_t pvr_reg(uint32_t a);
uint32_t* pvr_regs();

}  // namespace vs2
