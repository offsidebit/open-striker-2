// The model drawer: renders a model's meshes as tile-accelerator polygons through the SH-4 store queues.
//
// Pipeline (one call draws one model):
//   1. Set-up: the parameter block gives a highlight vector, the near limit, the light direction (divided by the
//      global model scale, which is then reset to 1) and two more words; a 64-byte frame on the game's stack keeps
//      the fade, viewport values, light colour and header masks - the sub-drawers read it there too.
//   2. Per mesh: header masks, and a fade below 1 moves the mesh to the translucent list. The bounding sphere is
//      transformed and tested against the near limit and the four screen edges: culled, inside, or crossing the
//      near plane. A change of list re-aims the store queues at that list (QACR0/1).
//   3. Accepted meshes: the texture id selects the colour source (a highlight row, plain lighting, constant
//      intensity) or hands the mesh to a sub-drawer (ids -2 and -3). Then, per block, a 32-byte polygon header (the
//      first one followed by the face colours) and the vertices: strips or independent triangles, projected
//      directly - or, when the mesh crosses the near plane, clipped through a four-slot vertex ring.
//   4. The list's write pointer is stored back after every mesh.
//
// The original is one hand-written assembly routine whose locals live in registers across its sub-routines
// (0C037B00, 0C038500, 0C037E60, 0C038300 and the helpers 0C0380E0..0C038460). Here those locals are the members of
// ModelDrawer and the sub-routines are its methods; only the two entries are bound. The sub-routines stay
// generated code that only the original entries call. The sub-drawers for ids -2 and -3 (0C0406E0, 0C03FB80,
// register-level rewrites in model_sub_drawers.cpp) use the same private register protocol, so the drawer's state
// is put into the CPU registers before calling them natively and read back afterwards (hand_over_to_sub_drawer).
//
// Data formats (offsets in bytes):
//   parameter block: +0 h2, +4 h0, +8 h1 (highlight vector), +12 near limit (float bits), +16 l2, +20 l0, +24 l1
//     (light direction), +28 ambient scale, +32 near z (1/w given to points created on the near plane).
//   model: a 24-byte header, then meshes.
//   mesh: +0 TA parameter control word (PCW), +4 ISP/TSP word, +8 TSP word, +12 texture word, +16 bounding sphere
//     (x, y, z, radius), +36 texture id (signed byte), +40 ambient intensity, +44 face colour ARGB, +60 face offset
//     colour ARGB, +76 body size, +80 body: blocks, ended by a word <= 0 - zero ends the model, a negative word is
//     the next mesh's PCW (its words +4..+12 follow).
//   block: flags (> 0), count, vertex records. A vertex record is 32 bytes {x, y, z, n0, n1, n2, u, v} with bit 0 of
//     x (and of v) set, or 8 bytes {word with bit 0 clear, offset} sharing the 32-byte record at record + 8 + offset.
//
// The transform matrix (XMTRX) is set up so that row 0 is the divisor w, rows 1 and 2 are the screen x and y before
// the division and row 3 is the view depth that is compared with the near limit. Depths in front of the camera are
// negative: a point is behind the near plane when the limit's bits are above the depth's bits as unsigned words
// (for negative floats that means a depth above the limit; the comparison is kept on the bits).
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <xmmintrin.h>

#include "abi.h"
#include "gfx/model_sub_drawers.h"
#include "gfx/native_mesh.h"
#include "gfx/vector_unit.h"
#include "frame.h"
#include "gpu_models.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::Vec4;

// --- Game data ------------------------------------------------------------------------------------------------

constexpr uint32_t kModelScale = 0x0C20E1A8;            // float; the light is divided by it, then it is reset to 1
constexpr uint32_t kEdgeMarginX = 0x0C1AD5B8;           // float margins of the screen-edge tests, per unit radius
constexpr uint32_t kEdgeMarginY = 0x0C1AD5BC;
constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kViewportX0 = 0x0C18A8BC, kViewportY0 = 0x0C18A8C0;
constexpr uint32_t kLightColour = 0x0C18A900;           // three floats: the face colour's R, G, B factors
constexpr uint32_t kOffsetColourFactors = 0x0C18A910;   // three floats: the face offset colour's R, G, B factors
constexpr uint32_t kHeaderMasks = 0x0C1BED74;           // words ORed into every mesh's PCW and TSP word
constexpr uint32_t kTranslucentTspPattern = 0x0C18A610; // xor pattern applied to the TSP word of faded meshes
constexpr uint32_t kListAddresses = 0x0C20F398;         // pointer to the TA lists' write pointers (one per type)
constexpr uint32_t kHeaderCache = 0x0C1BED80;           // PCW, ISP/TSP, TSP, texture word of the mesh being drawn
constexpr uint32_t kVertexRing = 0x0C1BEDC0;            // four 32-byte vertex slots used by the near-plane clipper
constexpr uint32_t kHighlightRows = 0x0C1AD1BC;         // base of the 512-byte highlight rows, by texture id
constexpr uint32_t kHighlightRowShift = 9;
constexpr int32_t kHighlightThreshold = 309;            // indices above it land in the curve table at 0C1AD690
constexpr uint32_t kMeshLoop = 0x0C0377CC, kBlockLoop = 0x0C0379D8,
                   kColourVertexLoop = 0x0C03FDD6;   // the original's loop heads
constexpr uint32_t kSubDrawerMinus2 = 0x0C0406E0;       // draws meshes with texture id -2
constexpr uint32_t kSubDrawerMinus3 = 0x0C03FB80;       // draws meshes with texture id -3

// --- Hardware ---------------------------------------------------------------------------------------------------

constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;   // QACR0/1
constexpr uint32_t kQueueAreaShift = 24;                // QACR takes the destination's top bits (area in bits 4..2)
constexpr uint32_t kStoreQueueBase = 0xE0000000;
constexpr uint32_t kStoreQueueOffsetMask = 0x03FFFFFF;
constexpr uint32_t kBlockBytes = 32;                    // one TA parameter, one store-queue flush

// Tile-accelerator parameter words.
constexpr uint32_t kStripEnd = 0xFFFFFFFF;              // vertex PCW with the end-of-strip bit
constexpr uint32_t kEdgePointStripEnd = 0xF0000000;     // the same, as the near-plane interpolator writes it
constexpr uint32_t kColourTypeHigh = 0x10;              // PCW bit 4: colour type 1 or 3 (no face colour follows)
constexpr uint32_t kColourTypeLow = 0x20;               // PCW bit 5: with bit 4 clear, intensity mode 1
constexpr uint32_t kGouraud = 0x2;                      // PCW bit 1
constexpr uint32_t kListTypeShift = 24, kListTypeMask = 7;
constexpr uint32_t kTranslucentList = 0x02000000;       // list type 2, ORed in ...
constexpr uint32_t kListTypeBit2 = 0x04000000;          // ... and list type bit 2 cleared
constexpr uint32_t kCullingShift = 27;                  // ISP/TSP word bits 28..27: culling mode
constexpr uint32_t kCullingMask = 3u << kCullingShift;

// Block flags.
constexpr uint32_t kBlockCulling = 0x3;
constexpr uint32_t kBlockTriangles = 0x08;              // unclipped: independent triangles instead of a strip
constexpr uint32_t kBlockClippedStrip = 0x10;           // clipped: strip clipper instead of triangle clipper
constexpr uint32_t kBlockGouraud = 0x40;
constexpr uint32_t kBlockContinues = 0x80;              // continues the strip that just ended (new count only)

// Vertex records.
constexpr uint32_t kInlineVertex = 1;                   // bit 0 of the first (and last) word of a 32-byte record
constexpr uint32_t kInlineVertexBytes = 32, kSharedVertexBytes = 8;
constexpr uint32_t kTriangleVertices = 3;

// The clip word: the near limit's float bits, whose lowest bit is reused as a flag (crosses the near plane between
// blocks; flat shading inside a clipper call).
constexpr uint32_t kClipFlag = 1;

float float_from(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// Byte shuffles of the SH-4 `swap.b` (the two low bytes) and `swap.w` (the two halves).
uint32_t swap_low_bytes(uint32_t x) { return (x & 0xFFFF0000u) | ((x & 0xFFu) << 8) | ((x >> 8) & 0xFFu); }
uint32_t swap_halves(uint32_t x) { return (x << 16) | (x >> 16); }

// Store-queue (or ring) writes: a register pair moved with a 64-bit `fmov` writes the first register at the lower
// address. The words go out to the tile accelerator only when the block is flushed with `pref` (mem_pref).
void put_pair(uint32_t address, float first, float second) {
    bus::store<float>(address, first);
    bus::store<float>(address + 4, second);
}
void put_word_pair(uint32_t address, uint32_t first, uint32_t second) {
    bus::store<uint32_t>(address, first);
    bus::store<uint32_t>(address + 4, second);
}

// The 64-byte frame on the game's stack. The sub-drawers read it through their caller's stack pointer.
class DrawFrame : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 64;

    float fade() const { return load<float>(at(0)); }
    float scale_magnitude() const { return load<float>(at(4)); }       // |model scale|
    float edge_margin_x() const { return load<float>(at(8)); }
    float edge_margin_y() const { return load<float>(at(12)); }
    float viewport_width() const { return load<float>(at(16)); }
    float viewport_height() const { return load<float>(at(20)); }
    float light_colour(uint32_t i) const { return load<float>(at(24 + 4 * i)); }
    float ambient_scale() const { return load<float>(at(36)); }
    uint32_t pcw_mask() const { return load<uint32_t>(at(40)); }
    uint32_t tsp_mask() const { return load<uint32_t>(at(44)); }
    float highlight(uint32_t i) const { return load<float>(at(48 + 4 * i)); }   // h0, h1, h2
    uint32_t near_z() const { return load<uint32_t>(at(60)); }

    uint32_t word(uint32_t offset) const { return at(offset); }
};

// The registers the prologue pushes above the frame, in push order from the top (sp - 4 downwards).
struct CalleeSaved {
    uint32_t pr;
    uint32_t r[7];      // r8..r14
    uint32_t fr[4];     // fr12..fr15
};
constexpr uint32_t kSavedBytes = 48;

// Keeps the callee-saved registers as the caller left them: the sub-drawer hand-over writes them, and the original
// restores them from its stack on return.
class SavedRegisters {
public:
    SavedRegisters() {
        values_.pr = g_cpu.pr;
        for (int i = 0; i < 7; ++i) values_.r[i] = g_cpu.r[8 + i];
        for (int i = 0; i < 4; ++i) values_.fr[i] = g_cpu.fr.u[12 + i];
    }
    ~SavedRegisters() {
        for (int i = 0; i < 7; ++i) g_cpu.r[8 + i] = values_.r[i];
        for (int i = 0; i < 4; ++i) g_cpu.fr.u[12 + i] = values_.fr[i];
    }
    SavedRegisters(const SavedRegisters&) = delete;
    SavedRegisters& operator=(const SavedRegisters&) = delete;

    // The pushes as the original leaves them on its stack: pr lowest, then r8..r14, then fr12..fr15.
    void push_image(uint32_t lowest) const {
        store<uint32_t>(lowest, values_.pr);
        for (uint32_t i = 0; i < 7; ++i) store<uint32_t>(lowest + 4 + 4 * i, values_.r[i]);
        for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(lowest + 32 + 4 * i, values_.fr[i]);
    }

private:
    CalleeSaved values_{};
};

// A mesh's four header words as they go into the polygon header (the ISP/TSP and texture words travel in floating
// registers in the original, as bit copies).
struct MeshHeader {
    uint32_t pcw, isp, tsp, texture;
};

// The face colour and face offset colour of a mesh, multiplied by the fade, the light colour and the offset factors.
struct FaceColours {
    float colour[4];        // A * fade, R * l0, G * l1, B * l2
    float offset[4];        // A, R * k0, G * k1, B * k2
};

// What fr0..fr7 and fr11 hold when a sub-drawer is called: the face colours (and the last offset factor) when the
// mesh computed them, otherwise what the edge tests left there. The sub-drawers start from these registers.
struct HeaderFloats {
    float low[8];           // fr0..fr7
    float fr11;
};

struct Vec3 {
    float x, y, z;
};

// Where a vertex record's 32 bytes of data are, and where the next record starts.
struct VertexRecord {
    uint32_t data, next;
};

VertexRecord locate_vertex(uint32_t record) {
    if (load<uint32_t>(record) & kInlineVertex) return {record, record + kInlineVertexBytes};
    return {record + kSharedVertexBytes + load<uint32_t>(record + 4), record + kSharedVertexBytes};
}

// The fields of a vertex's data.
struct VertexData {
    float x, y, z, n0, n1, n2;
    uint32_t u, v;          // bit copies

    explicit VertexData(uint32_t data) {
        // Nearly always eight consecutive words of main RAM: one copy instead of eight checked loads.
        if (is_ram(data) && (data & 0xFFFFFF) <= 0x1000000 - sizeof(VertexData)) {
            std::memcpy(this, g_ram + (data & 0xFFFFFF), sizeof(VertexData));
            return;
        }
        x = load<float>(data);
        y = load<float>(data + 4);
        z = load<float>(data + 8);
        n0 = load<float>(data + 12);
        n1 = load<float>(data + 16);
        n2 = load<float>(data + 20);
        u = load<uint32_t>(data + 24);
        v = load<uint32_t>(data + 28);
    }
};
static_assert(sizeof(VertexData) == 32, "VertexData mirrors the 32-byte vertex record");

// XMTRX held in registers for a loop that does not change it: `ftrv` as four packed products summed column by
// column, in the order vector_unit::transform sums each row (bit-identical: the same IEEE single operations).
struct MatrixColumns {
    __m128 c0, c1, c2, c3;
    MatrixColumns()
        : c0(_mm_loadu_ps(g_cpu.xf.f)),
          c1(_mm_loadu_ps(g_cpu.xf.f + 4)),
          c2(_mm_loadu_ps(g_cpu.xf.f + 8)),
          c3(_mm_loadu_ps(g_cpu.xf.f + 12)) {}
    Vec4 transform(float x, float y, float z) const {
        __m128 r = _mm_add_ps(_mm_mul_ps(c0, _mm_set1_ps(x)), _mm_mul_ps(c1, _mm_set1_ps(y)));
        r = _mm_add_ps(r, _mm_mul_ps(c2, _mm_set1_ps(z)));
        r = _mm_add_ps(r, _mm_mul_ps(c3, _mm_set1_ps(1.0f)));
        Vec4 out;
        _mm_storeu_ps(&out.x, r);
        return out;
    }
};

// A vertex transformed and lit for the clipper (0C0380E0).
struct LitVertex {
    uint32_t depthBits;     // row 3 of the transform, as bits
    float x, y;             // rows 1 and 2, not yet divided
    float inverseW;         // 1 / row 0
    float intensity, offset;
    uint32_t texCoords;     // address of the record's (u, v)
    bool behind;            // behind the near plane
    float colour[4];        // vertex-colour meshes: alpha, red, green, blue
};

// A ring slot: {depth bits, x, y, 1/w, u, v, intensity, offset}.
uint32_t ring_slot(uint32_t index) { return kVertexRing + (index & 3) * kBlockBytes; }

class ModelDrawer {
public:
    explicit ModelDrawer(DrawFrame frame) : frame_(frame) {}

    void set_up(uint32_t model, uint32_t parameters, float fade);
    void draw_meshes();

private:
    enum class Shading { Lit, Constant, Highlight };

    uint32_t next_word() {
        const uint32_t word = load<uint32_t>(cursor_);
        cursor_ += 4;
        return word;
    }
    MeshHeader read_header_tail(uint32_t pcw) {
        MeshHeader header{pcw, 0, 0, 0};
        header.isp = next_word();
        header.tsp = next_word();
        header.texture = next_word();
        return header;
    }

    // Mesh level.
    bool draw_mesh(MeshHeader& header);
    bool cull_mesh(MeshHeader& header, uint32_t mesh, float fade);
    void make_translucent(MeshHeader& header) const;
    FaceColours face_colours(uint32_t mesh, float fade) const;
    void put_face_colours(uint32_t address, const FaceColours& colours) const;
    bool hand_over_to_sub_drawer(uint32_t address, const HeaderFloats& floats, uint32_t r0, uint32_t r1, uint32_t r2,
                                 uint32_t fpul, MeshHeader& header);

    // Block level.
    void send_block_header(uint32_t flags);
    // Meshes with a colour in every vertex (texture id -3), drawn in blocks that do not cross the near plane.
    bool can_draw_colour_mesh() const;
    void send_colour_block_header(uint32_t flags);
    void emit_colour_vertices(bool triangles);
    void submit_colour_vertex(float x, float y, float inverseW, uint32_t u, uint32_t v, const float colour[4],
                              bool stripEnd);
    // A header or vertex as values: straight to the TA for a FIFO list, into a run for a list built in RAM.
    void submit_header(const TaHeader& header) const {
        if (fifo_)
            ta_native_header_direct(header);
        else
            ta_native_run_header(ta_list_destination(listWrite_), header);
    }
    void submit_vertex64(const TaVertex64& vertex) const {
        if (fifo_)
            ta_native_vertex64_direct(vertex);
        else
            ta_native_run_vertex64(ta_list_destination(listWrite_), vertex);
    }
    void submit_vertex(const TaVertex& vertex) const {
        if (fifo_)
            ta_native_vertex_direct(vertex);
        else
            ta_native_run_vertex(ta_list_destination(listWrite_), vertex);
    }
    void submit_vertices(const TaVertex* vertices, uint32_t count) const {
        if (fifo_)
            ta_native_vertices_direct(vertices, count);
        else
            ta_native_run_vertices(ta_list_destination(listWrite_), vertices, count);
    }
    // A block submitted as values advances the list and the queue as a written block does, without the write.
    void skip_block() {
        listWrite_ += kBlockBytes;
        queue_ += kBlockBytes;
    }
    void finish_block(uint32_t block) {
        listWrite_ += kBlockBytes;
        mem_pref(block);
        queue_ += kBlockBytes;
    }
    Shading shading() const {
        if (colourSource_ == 0) return Shading::Lit;
        return (colourSource_ & 1) ? Shading::Constant : Shading::Highlight;
    }
    void emit_vertices(bool triangles);
    bool emit_vertices_packed(bool triangles);
    bool transform_mesh();
    bool emit_mesh_block();
    bool emit_vertices_gpu(uint32_t flags);   // --gpu-transform (render/gpu_models.h)

    // Near-plane clipping.
    LitVertex light_vertex();
    bool emit_lit_vertex(const LitVertex& vertex, uint32_t& remaining);
    void store_ring(uint32_t index, const LitVertex& vertex) const;
    void copy_colour_back(uint32_t newest) const;
    void emit_ring_vertex(uint32_t index, bool stripEnd);
    void emit_near_point(uint32_t from, uint32_t to, bool stripEnd);
    uint32_t triangle_behind_bits() const;
    void step_back() {
        cursor_ -= kSharedVertexBytes;
        if (load<uint32_t>(cursor_ + 4) & kInlineVertex) cursor_ -= kInlineVertexBytes - kSharedVertexBytes;
    }
    void step_forward() {
        const uint32_t word = load<uint32_t>(cursor_);
        cursor_ += kSharedVertexBytes;
        if (word & kInlineVertex) cursor_ += kInlineVertexBytes - kSharedVertexBytes;
    }
    bool behind_near_plane(float depth) const { return clipWord_ > float_bits(depth); }
    void clip_strip();
    void clip_triangles();

    DrawFrame frame_;
    uint32_t cursor_ = 0;           // read position in the model
    uint32_t listWrite_ = 0;        // the current TA list's write pointer
    uint32_t queue_ = 0;            // store-queue address of the next 32-byte block
    bool fifo_ = false;             // the current list goes straight to the TA and is submitted as values
    bool ram_ = false;              // the current list is built in RAM: its native parameters go into runs
    bool colourMesh_ = false;       // this mesh is drawn by the vertex-colour blocks below
    // The vertex-colour clipper's ring of four vertices (the original keeps them in scratch memory at 0C03FCA0).
    struct ColourSlot {
        uint32_t depthBits;
        float x, y, inverseW;
        uint32_t u, v;
        float colour[4];
    } colourRing_[4] = {};
    LitVertex light_colour_vertex();
    float colourFactors_[4] = {};   // alpha, red, green, blue scales of its vertex colours
    bool direct_ = false;  // this mesh is submitted as values (the texture-id sub-drawers write queue bytes)
    // The mesh in the port's own form, when it is drawn from that, and its vertices in the frame.
    const NativeMesh* mesh_ = nullptr;
    uint32_t meshBody_ = 0;      // address of its vertex records
    uint32_t meshBlock_ = 0;     // the next block
    bool meshReady_ = false;     // the vertices are computed
    uint32_t meshFirst_ = 0;     // position of the first one
    float meshNearest_ = 0.0f;   // the largest 1/w
    TaHeader meshHeader_{};      // its first polygon header, which has the face colours ...
    bool meshHasFace_ = false;   // ... unless it goes on with those of the mesh before
    FaceColours pendingFace_{};  // the face colours of a native mesh, for its first block header
    uint32_t listTable_ = 0;  // the lists' write pointers
    uint32_t listOffset_ = 0;  // byte offset of the current list's pointer in it
    uint32_t clipWord_ = 0;  // near limit bits + flag
    uint32_t colourSource_ = 0;  // highlight row address, 0 (lit) or the negative texture id
    Vec3 highlight_{};  // highlight vector (the strip loops also pass every second vertex through it)
    Vec4 light_{};  // light direction and, in w, the mesh's ambient intensity
};

// --- Set-up ---------------------------------------------------------------------------------------------------

void ModelDrawer::set_up(uint32_t model, uint32_t parameters, float fade) {
    constexpr uint32_t kModelHeaderBytes = 24;
    constexpr uint32_t kSignBit = 0x80000000u;
    cursor_ = model + kModelHeaderBytes;
    const float scale = load<float>(kModelScale);
    const float inverseScale = 1.0f / scale;
    store<float>(frame_.word(0), fade);
    store<uint32_t>(frame_.word(4), float_bits(scale) & ~kSignBit);
    store<float>(kModelScale, 1.0f);
    store<uint32_t>(frame_.word(8), load<uint32_t>(kEdgeMarginX));
    store<uint32_t>(frame_.word(16), load<uint32_t>(kViewportWidth));
    store<uint32_t>(frame_.word(12), load<uint32_t>(kEdgeMarginY));
    store<uint32_t>(frame_.word(20), load<uint32_t>(kViewportHeight));

    highlight_ = {load<float>(parameters + 4), load<float>(parameters + 8), load<float>(parameters + 0)};
    clipWord_ = load<uint32_t>(parameters + 12);
    // Development aid (VS2_TEST_NEAR_SCALE=f): scales the near limit so that many more meshes and vertices are clipped,
    // to compare the native clippers with the generated ones; both see the same limit.
    static const float testScale =
        std::getenv("VS2_TEST_NEAR_SCALE") ? std::strtof(std::getenv("VS2_TEST_NEAR_SCALE"), nullptr) : 0.0f;
    if (testScale != 0.0f)
        clipWord_ = float_bits(float_from(clipWord_ & ~kClipFlag) * testScale) | (clipWord_ & kClipFlag);
    store<uint32_t>(frame_.word(56), load<uint32_t>(parameters + 0));
    store<uint32_t>(frame_.word(48), load<uint32_t>(parameters + 4));
    store<uint32_t>(frame_.word(52), load<uint32_t>(parameters + 8));
    // fr15 is not set up here: every accepted mesh loads its ambient intensity before anything reads it.
    light_ = {load<float>(parameters + 20) * inverseScale, load<float>(parameters + 24) * inverseScale,
              load<float>(parameters + 16) * inverseScale, g_cpu.fr.f[15]};
    store<uint32_t>(frame_.word(36), load<uint32_t>(parameters + 28));
    store<uint32_t>(frame_.word(60), load<uint32_t>(parameters + 32));
    for (uint32_t i = 0; i < 3; ++i) store<uint32_t>(frame_.word(24 + 4 * i), load<uint32_t>(kLightColour + 4 * i));
    store<uint32_t>(frame_.word(40), load<uint32_t>(kHeaderMasks));
    store<uint32_t>(frame_.word(44), load<uint32_t>(kHeaderMasks + 4));

    listTable_ = load<uint32_t>(kListAddresses);
    listOffset_ = 0xFFFFFFFF;  // no list yet: the first mesh always sets the queue area
}

void ModelDrawer::draw_meshes() {
    MeshHeader header = read_header_tail(next_word());
    do {
        header.pcw |= frame_.pcw_mask();
        header.tsp |= frame_.tsp_mask();
        // The original's loop back-edges are interrupt safe points: the store-queue area writes advance emulated
        // time, so an event can fall due inside the drawer and is taken at the next back-edge.
        loop_back_edge(kMeshLoop);
    } while (draw_mesh(header));
}

// --- Meshes ---------------------------------------------------------------------------------------------------

// A faded mesh goes to the translucent list ((type | 2) & ~4) and its TSP word gets alpha blending: the original
// ORs and xors fields while rotating the word with swap.w / swap.b, which leaves byte 3 = (b3 | 0xFC) ^ p0,
// byte 2 = (b2 | 0x10) ^ p1, byte 1 = b1 ^ p3, byte 0 = (b0 | 0xC0) ^ p2 for the pattern bytes p3..p0.
void ModelDrawer::make_translucent(MeshHeader& header) const {
    const uint32_t pattern = load<uint32_t>(kTranslucentTspPattern);
    header.pcw |= kTranslucentList;
    uint32_t tsp = header.tsp | 0xC0;
    tsp = swap_halves(tsp) | 0x10;
    tsp = swap_low_bytes(tsp) | 0xFC;
    tsp ^= pattern;
    header.tsp = swap_halves(swap_low_bytes(tsp));
    header.pcw &= ~kListTypeBit2;
}

FaceColours ModelDrawer::face_colours(uint32_t mesh, float fade) const {
    FaceColours c{};
    c.colour[0] = load<float>(mesh + 44) * fade;
    for (uint32_t i = 1; i < 4; ++i) c.colour[i] = load<float>(mesh + 44 + 4 * i) * frame_.light_colour(i - 1);
    c.offset[0] = load<float>(mesh + 60);
    for (uint32_t i = 1; i < 4; ++i)
        c.offset[i] = load<float>(mesh + 60 + 4 * i) * load<float>(kOffsetColourFactors + 4 * (i - 1));
    return c;
}

// The second half of a 64-byte intensity-mode-1 polygon header: face colour at +0, face offset colour at +16,
// written from the top down in pairs.
void ModelDrawer::put_face_colours(uint32_t address, const FaceColours& c) const {
    put_pair(address + 24, c.offset[2], c.offset[3]);
    put_pair(address + 16, c.offset[0], c.offset[1]);
    put_pair(address + 8, c.colour[2], c.colour[3]);
    put_pair(address + 0, c.colour[0], c.colour[1]);
}

// Draws one mesh; `header` holds its four words (cursor at +16). Returns false at the end of the model, otherwise
// leaves the next mesh's words in `header`.
bool ModelDrawer::draw_mesh(MeshHeader& header) {
    const uint32_t mesh = cursor_ - 16;
    const float fade = frame_.fade();
    if (1.0f > fade) make_translucent(header);

    const uint32_t listOffset = ((header.pcw >> kListTypeShift) & kListTypeMask) << 2;
    const Vec4 centre =
        vector_unit::transform({load<float>(mesh + 16), load<float>(mesh + 20), load<float>(mesh + 24), 1.0f});
    const float radius = load<float>(mesh + 28) * frame_.scale_magnitude();
    const bool sameList = listOffset == listOffset_;
    listOffset_ = listOffset;
    listWrite_ = load<uint32_t>(listTable_ + listOffset_);
    if (!sameList) {
        bus::store<uint32_t>(kQueueAreaControl0, listWrite_ >> kQueueAreaShift);
        bus::store<uint32_t>(kQueueAreaControl1, listWrite_ >> kQueueAreaShift);
    }
    cursor_ = mesh + 32;
    queue_ = kStoreQueueBase | (listWrite_ & kStoreQueueOffsetMask);
    const bool native = ta_native_enabled();
    fifo_ = native && ta_fifo_list(listWrite_);
    ram_ = native && ta_ram_list(listWrite_);
    direct_ = false;
    colourMesh_ = false;

    // The sphere against the near limit (the flag bit of the previous mesh is still part of the limit here). The
    // far side is depth + R - R - R, computed in that order.
    const uint32_t limitBits = clipWord_;
    const float limit = float_from(limitBits);
    const float nearSide = centre.w + radius;
    const float farSide = (nearSide - radius) - radius;
    clipWord_ &= ~kClipFlag;
    if (nearSide > limit) {
        clipWord_ += kClipFlag;  // crosses the near plane ...
        if (farSide > limit) return cull_mesh(header, mesh, fade);  // ... or lies entirely behind it
    }

    // The four screen edges, in screen units times w. The header cache words are stored as the tests pass.
    const float w = centre.x;
    const float negativeRadius = -radius;
    const float left = frame_.edge_margin_x() * negativeRadius;
    const float dx = centre.y - load<float>(kViewportX0) * w;
    store<uint32_t>(kHeaderCache + 12, header.texture);
    const float top = frame_.edge_margin_y() * negativeRadius;
    if (!(dx > left)) return cull_mesh(header, mesh, fade);
    const float dy = centre.z - load<float>(kViewportY0) * w;
    store<uint32_t>(kHeaderCache + 8, header.tsp);
    if (!(dy > top)) return cull_mesh(header, mesh, fade);
    const float right = frame_.viewport_width() * w - left;
    store<uint32_t>(kHeaderCache + 4, header.isp);
    if (dx > right) return cull_mesh(header, mesh, fade);
    const float bottom = frame_.viewport_height() * w - top;
    store<uint32_t>(kHeaderCache + 0, header.pcw);
    if (dy > bottom) return cull_mesh(header, mesh, fade);

    // Accepted.
    const int8_t textureId = load<int8_t>(mesh + 36);
    direct_ = (fifo_ || ram_) && textureId != -2 && textureId != -3;
    float ambient = load<float>(mesh + 40);
    cursor_ = mesh + 80;
    HeaderFloats floats{{right, left, float_from(header.isp), top, w, frame_.light_colour(0), frame_.light_colour(1),
                         frame_.light_colour(2)},
                        fade};
    uint32_t afterColours = mesh + 44;
    if ((header.pcw & kColourTypeHigh) == 0) {
        // Face colours, sent with the first block header.
        const FaceColours c = face_colours(mesh, fade);
        if (direct_)
            pendingFace_ = c;
        else
            put_face_colours(queue_ + kBlockBytes, c);
        floats = {
            {c.colour[0], c.colour[1], c.colour[2], c.colour[3], c.offset[0], c.offset[1], c.offset[2], c.offset[3]},
            load<float>(kOffsetColourFactors + 8)};
        afterColours = mesh + 76;
    }

    colourSource_ = signed_index(textureId);
    if (textureId >= 0) {
        if (textureId > 0) {
            highlight_ = {frame_.highlight(0), frame_.highlight(1), frame_.highlight(2)};
            colourSource_ = (colourSource_ << kHighlightRowShift) + kHighlightRows;
        }
        ambient = ambient * frame_.ambient_scale();
    } else if (textureId == -2) {
        light_.w = ambient;
        return hand_over_to_sub_drawer(kSubDrawerMinus2, floats, kSubDrawerMinus2, 8, afterColours, limitBits, header);
    } else if (textureId == -3) {
        constexpr uint32_t kAmbientScaleOffset = 36;
        floats.low[1] = frame_.ambient_scale();
        light_.w = ambient * frame_.ambient_scale();
        if (!can_draw_colour_mesh())
            return hand_over_to_sub_drawer(kSubDrawerMinus3, floats, kAmbientScaleOffset, kSubDrawerMinus3,
                                           afterColours, limitBits, header);
        // The sub-drawer scales the vertex colours by the fade and the light colour, each divided by 255.
        static const float kColourScale = float_from(0x3B808080u);   // 1 / 255
        colourFactors_[0] = frame_.fade() * kColourScale;
        for (uint32_t i = 0; i < 3; ++i) colourFactors_[1 + i] = frame_.light_colour(i) * kColourScale;
        colourMesh_ = true;
        direct_ = true;
        ambient = light_.w;
    } else {
        ambient = 1.0f;
    }
    light_.w = ambient;
    mesh_ = direct_ && !colourMesh_ && !g_gpuTransform ? native_mesh_at(mesh) : nullptr;
    meshHasFace_ = false;
    meshBody_ = mesh + 80;
    meshBlock_ = 0;
    meshReady_ = false;

    for (;;) {
        loop_back_edge(kBlockLoop);
        const uint32_t word = next_word();
        if (static_cast<int32_t>(word) <= 0) {
            store<uint32_t>(listTable_ + listOffset_, listWrite_);
            if (word == 0) return false;
            header = read_header_tail(word);
            return true;
        }
        if (colourMesh_) {
            send_colour_block_header(word);
            const bool crossesNearPlane = (clipWord_ & kClipFlag) != 0;
            clipWord_ &= ~kClipFlag;
            if (!crossesNearPlane) {
                emit_colour_vertices((word & kBlockTriangles) != 0);
                continue;
            }
            // The clipper for triangle blocks (0C0404E0) jumps through a table that was never compiled: no recorded
            // session reaches it, and the original would stop there too.
            if (!(word & kBlockClippedStrip)) sh4_fatal("vertex-colour mesh: clipped triangle block", g_cpu.pr);
            if ((word & kBlockGouraud) == 0) clipWord_ += kClipFlag;   // flat: the clipper copies colours back
            clip_strip();
            continue;
        }
        send_block_header(word);
        const bool crossesNearPlane = (clipWord_ & kClipFlag) != 0;
        clipWord_ &= ~kClipFlag;
        if (!crossesNearPlane) {
            if (mesh_ && emit_mesh_block()) continue;
            if (!(g_gpuTransform && emit_vertices_gpu(word))) emit_vertices((word & kBlockTriangles) != 0);
        } else {
            if ((word & kBlockGouraud) == 0) clipWord_ += kClipFlag;  // flat: the clipper copies colours back
            if (word & kBlockClippedStrip)
                clip_strip();
            else
                clip_triangles();
        }
    }
}

// A culled mesh: its PCW is left in the store queue (not sent), the body is skipped, and an intensity-mode-1 mesh
// still sends a 64-byte header (zero ISP/TSP/texture words, the face colours) so that later meshes in intensity
// mode 2, which reuse the last face colour, get the right one.
bool ModelDrawer::cull_mesh(MeshHeader& header, uint32_t mesh, float fade) {
    const uint32_t bodyBytes = load<uint32_t>(mesh + 76);
    bus::store<uint32_t>(queue_, header.pcw);
    const uint32_t next = mesh + 80 + bodyBytes;
    const uint32_t nextPcw = load<uint32_t>(next);
    cursor_ = next + 4;
    if (nextPcw == 0) return false;
    if ((header.pcw & kColourTypeHigh) == 0 && (header.pcw & kColourTypeLow) != 0) {
        const FaceColours c = face_colours(mesh, fade);
        if (fifo_ || ram_) {
            TaHeader out{header.pcw, 0, 0, 0, true, {}};
            for (int i = 0; i < 4; ++i) {
                out.face[i] = c.colour[i];
                out.face[4 + i] = c.offset[i];
            }
            submit_header(out);
            queue_ += 2 * kBlockBytes;
        } else {
            bus::store<uint32_t>(queue_ + 4, 0);
            bus::store<uint32_t>(queue_ + 8, 0);
            bus::store<uint32_t>(queue_ + 12, 0);
            mem_pref(queue_);
            put_face_colours(queue_ + kBlockBytes, c);
            mem_pref(queue_ + kBlockBytes);
        }
        listWrite_ += 2 * kBlockBytes;
        store<uint32_t>(listTable_ + listOffset_, listWrite_);
    }
    header = read_header_tail(nextPcw);
    return true;
}

// The sub-drawers for texture ids -2 and -3 continue with the drawer's registers: cursor in r4, list pointer r5,
// store queue r6, near z r7, the id r8, the header cache r9, list table r10, list offset r11, clip word r12, the
// header's floats in fr0..fr7 and fr11, the highlight vector fr8..fr10, light and ambient fr12..fr15, T set. They
// draw the mesh, store the list pointer back and return with the next mesh's PCW in r8 and its +4 words at r4, or
// with T set at the end of the model. (r0..r3 and FPUL get the values the original has at its jsr.)
//
// The sub-drawers are native (model_sub_drawers.cpp) and called directly, as call_game would run them: pr is the
// native caller's marker during the call, r14 is restored afterwards, and the call starts with the interrupt safe
// point every bound function starts with. With the differential checker or VS2_DISABLE_REWRITES the call goes
// through the dispatcher instead, which compares them with (or runs) the originals.
void enter_sub_drawer(uint32_t address) {
    constexpr uint32_t kNativeCaller = 0xFFFFFFF2u;   // call_game's return address
    const uint32_t returnAddress = g_cpu.pr, context = g_cpu.r[14];
    g_cpu.pr = kNativeCaller;
    if (g_rewritesRunDirectly) {
        RC_CHECK(&g_cpu, address);
        if (address == kSubDrawerMinus3)
            call_native<model_subdrawer_vertex_colour>(&g_cpu);
        else
            call_native<model_subdrawer_bump>(&g_cpu);
    } else {
        rc_call(&g_cpu, address, kNativeCaller);
    }
    g_cpu.pr = returnAddress;
    g_cpu.r[14] = context;
}

bool ModelDrawer::hand_over_to_sub_drawer(uint32_t address, const HeaderFloats& floats, uint32_t r0, uint32_t r1,
                                          uint32_t r2, uint32_t fpul, MeshHeader& header) {
    constexpr uint32_t kFrameReadPosition = 36;  // the original's frame read pointer after the header values
    g_cpu.r[0] = r0;
    g_cpu.r[1] = r1;
    g_cpu.r[2] = r2;
    g_cpu.r[3] = frame_.word(kFrameReadPosition);
    g_cpu.r[4] = cursor_;
    g_cpu.r[5] = listWrite_;
    g_cpu.r[6] = queue_;
    g_cpu.r[7] = frame_.near_z();
    g_cpu.r[8] = colourSource_;
    g_cpu.r[9] = kHeaderCache;
    g_cpu.r[10] = listTable_;
    g_cpu.r[11] = listOffset_;
    g_cpu.r[12] = clipWord_;
    for (int i = 0; i < 8; ++i) g_cpu.fr.f[i] = floats.low[i];
    g_cpu.fr.f[8] = highlight_.x;
    g_cpu.fr.f[9] = highlight_.y;
    g_cpu.fr.f[10] = highlight_.z;
    g_cpu.fr.f[11] = floats.fr11;
    g_cpu.fr.f[12] = light_.x;
    g_cpu.fr.f[13] = light_.y;
    g_cpu.fr.f[14] = light_.z;
    g_cpu.fr.f[15] = light_.w;
    g_cpu.fpul = fpul;
    g_cpu.t = 1;
    enter_sub_drawer(address);

    cursor_ = g_cpu.r[4];
    listTable_ = g_cpu.r[10];
    listOffset_ = g_cpu.r[11];
    clipWord_ = g_cpu.r[12];
    highlight_ = {g_cpu.fr.f[8], g_cpu.fr.f[9], g_cpu.fr.f[10]};
    light_ = {g_cpu.fr.f[12], g_cpu.fr.f[13], g_cpu.fr.f[14], g_cpu.fr.f[15]};
    if (g_cpu.t) return false;
    header = read_header_tail(g_cpu.r[8]);
    return true;
}

// --- Blocks ---------------------------------------------------------------------------------------------------

// The block's 32-byte polygon header from the header cache: the Gouraud bit and the culling mode come from the block
// flags (the culling mode flipped when the PCW mask is negative - mirrored geometry). The first block of a mesh
// marks the cached PCW with colour type bit 4 (intensity mode 2: reuse the face colour) and also sends the face
// colour block written behind its header.
void ModelDrawer::send_block_header(uint32_t flags) {
    uint32_t control = (load<uint32_t>(kHeaderCache) & ~kGouraud) | ((flags & kBlockGouraud) >> 5);
    const bool firstBlock = (control & kColourTypeHigh) == 0;
    if (firstBlock) store<uint32_t>(kHeaderCache, control | kColourTypeHigh);
    uint32_t culling = flags & kBlockCulling;
    if (static_cast<int32_t>(frame_.pcw_mask()) < 0) culling ^= 1;
    const uint32_t isp = (load<uint32_t>(kHeaderCache + 4) & ~kCullingMask) | (culling << kCullingShift);
    if (direct_) {
        TaHeader out{control, isp, load<uint32_t>(kHeaderCache + 8), load<uint32_t>(kHeaderCache + 12), firstBlock, {}};
        if (firstBlock) {
            for (int i = 0; i < 4; ++i) {
                out.face[i] = pendingFace_.colour[i];
                out.face[4 + i] = pendingFace_.offset[i];
            }
            meshHeader_ = out;
            meshHasFace_ = true;
        }
        submit_header(out);
        const uint32_t bytes = firstBlock ? 2 * kBlockBytes : kBlockBytes;
        listWrite_ += bytes;
        queue_ += bytes;
        return;
    }
    const uint32_t block = queue_;
    put_word_pair(block + 8, load<uint32_t>(kHeaderCache + 8), load<uint32_t>(kHeaderCache + 12));
    put_word_pair(block + 0, control, isp);
    finish_block(block);
    if (firstBlock) finish_block(queue_);
}

// --- Meshes with a colour in every vertex (texture id -3) -------------------------------------------------------
//
// The original hands these to a sub-drawer (0C03FB80 and its stages) that writes a 32-byte header and 64-byte
// vertices: {PCW, x, y, 1/w, u, v, -, -} then the colour as four floats (alpha, red, green, blue) and an empty offset
// colour. A vertex record is {x, y, z, packed normal + lit flag, ARGB, -, u, v}. A lit vertex (flag byte > 0)
// takes ambient + diffuse / 127 for its red, green and blue. Blocks that cross the near plane are not drawn here.

constexpr uint32_t kSubDrawerHook = 0x0C18A928;   // when set the sub-drawer jumps to it instead of drawing

bool ModelDrawer::can_draw_colour_mesh() const { return (fifo_ || ram_) && load<uint32_t>(kSubDrawerHook) == 0; }

// The block's polygon header from the header cache: Gouraud from the block flags, the colour type forced to
// floating, culling as for the lit blocks. One 32-byte block.
void ModelDrawer::send_colour_block_header(uint32_t flags) {
    constexpr uint32_t kColourTypeMask = 0x30, kFloatingColour = 0x10, kGouraudBit = 2, kBlockGouraudBit = 0x40;
    uint32_t control = load<uint32_t>(kHeaderCache) & ~kGouraudBit;
    control |= (flags & kBlockGouraudBit) >> 5;
    control = (control & ~kColourTypeMask) | kFloatingColour;
    uint32_t culling = flags & kBlockCulling;
    if (static_cast<int32_t>(frame_.pcw_mask()) < 0) culling ^= 1;
    const uint32_t isp = (load<uint32_t>(kHeaderCache + 4) & ~kCullingMask) | (culling << kCullingShift);
    submit_header({control, isp, load<uint32_t>(kHeaderCache + 8), load<uint32_t>(kHeaderCache + 12), false, {}});
    skip_block();
}

// The strip or triangle block's vertices (0C03FDC0 and 0C03FEE0), as for emit_vertices: the count follows the flags;
// strips chain through kBlockContinues.
void ModelDrawer::emit_colour_vertices(bool triangles) {
    static const float kLitScale = float_from(0x3C010204u);   // 1 / 127
    uint32_t triangleCount = 0, remaining;
    if (triangles) {
        triangleCount = next_word();
        remaining = kTriangleVertices;
    } else {
        remaining = next_word();
    }
    for (;;) {
        loop_back_edge(kColourVertexLoop);
        const VertexRecord record = locate_vertex(cursor_);
        cursor_ = record.next;
        const uint32_t data = record.data;
        const Vec4 t = vector_unit::transform({load<float>(data), load<float>(data + 4), load<float>(data + 8), 1.0f});
        const float inverseW = 1.0f / t.x;
        const uint32_t normals = load<uint32_t>(data + 12), colour = load<uint32_t>(data + 16);
        const bool lit = static_cast<int8_t>(normals >> 24) > 0;

        float alpha = static_cast<float>(colour >> 24) * colourFactors_[0];
        float red = static_cast<float>((colour >> 16) & 0xFF), green = static_cast<float>((colour >> 8) & 0xFF);
        float blue = static_cast<float>(colour & 0xFF) * colourFactors_[3];
        if (lit) {
            // fipr: light . (n1, n0, n2), then ambient + diffuse / 127 when the light shines on it.
            float scale = light_.w;
            const float diffuse = vector_unit::dot({light_.x, light_.y, light_.z, 0.0f},
                                                   {static_cast<float>(static_cast<int8_t>(normals >> 8)),
                                                    static_cast<float>(static_cast<int8_t>(normals)),
                                                    static_cast<float>(static_cast<int8_t>(normals >> 16)), 0.0f});
            if (diffuse > 0.0f) scale = scale + diffuse * kLitScale;
            red = red * scale;
            green = green * scale;
            blue = blue * scale;
        }
        green = green * colourFactors_[2];
        red = red * colourFactors_[1];

        const bool stripEnds = --remaining == 0;
        bool done = false;
        if (stripEnds) {
            if (triangles) {
                if (--triangleCount == 0)
                    done = true;
                else
                    remaining = kTriangleVertices;
            } else {
                const uint32_t following = load<uint32_t>(cursor_);
                if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                    remaining = load<uint32_t>(cursor_ + 4);
                    cursor_ += 8;
                } else {
                    done = true;
                }
            }
        }
        submit_vertex64({t.y * inverseW,
                         t.z * inverseW,
                         inverseW,
                         load<uint32_t>(data + 24),
                         load<uint32_t>(data + 28),
                         {alpha, red, green, blue},
                         {0.0f, 0.0f, 0.0f, 0.0f},
                         stripEnds});
        listWrite_ += 2 * kBlockBytes;
        queue_ += 2 * kBlockBytes;
        if (done) return;
    }
}

// 0C037B00 (strips, chained through kBlockContinues) and 0C038500 (independent triangles): every vertex is
// transformed, divided by w and written as one TA vertex {PCW, x, y, 1/w, u, v, intensity, offset}.
//   Constant (odd colour source): intensity 1 and offset 0, written once into both store queues (+24).
//   Lit (colour source 0): ambient, plus the diffuse term (light . normal) when positive; offset 0.
//   Highlight (even colour source): the same, and when lit the offset intensity is read from the highlight row at
//     the truncated highlight . (normal, diffuse) product if that is above 309.
// The original pipelines two vertices at a time; its PCW is a store-queue address (only the top bits matter to the
// TA: vertex, not end of strip), and which address it has at hand differs per variant - those low bits are kept.
// For the strip's last vertex it is 0xFFFFFFFF (end of strip).
// The usual case of emit_vertices, four vertices at a time: a block submitted as values whose records are all in main
// RAM. Every lane computes what the loop of emit_vertices does, in the same order. Returns false, with nothing
// changed, when the block needs that loop.
bool ModelDrawer::emit_vertices_packed(bool triangles) {
    constexpr uint32_t kRamBytes = 0x1000000, kRamMask = kRamBytes - 1;
    static std::vector<const uint8_t*> records;   // the vertices' data (storage reused, here and below)
    static std::vector<uint32_t> lastOfStrip;     // positions of the vertices that end a strip
    static std::vector<TaVertex> elsewhere;       // the vertices, when they cannot be computed in their list
    records.clear();
    lastOfStrip.clear();

    // Where every vertex is, and which ones end a strip.
    uint32_t cursor = cursor_, triangleCount = 0, remaining = 0;
    const auto word_at = [](uint32_t address) {
        uint32_t w;
        std::memcpy(&w, g_ram + (address & kRamMask), 4);
        return w;
    };
    const auto in_ram = [](uint32_t address) { return is_ram(address) && (address & kRamMask) <= kRamBytes - 64; };
    if (!in_ram(cursor)) return false;
    if (triangles) {
        triangleCount = word_at(cursor);
        remaining = kTriangleVertices;
    } else {
        remaining = word_at(cursor);
    }
    cursor += 4;
    for (bool done = false; !done;) {
        if (!in_ram(cursor)) return false;
        uint32_t data = cursor;
        if (word_at(cursor) & kInlineVertex) {
            cursor += kInlineVertexBytes;
        } else {
            data = cursor + kSharedVertexBytes + word_at(cursor + 4);
            cursor += kSharedVertexBytes;
            if (!in_ram(data)) return false;
        }
        records.push_back(g_ram + (data & kRamMask));
        const bool stripEnds = --remaining == 0;
        if (!stripEnds) continue;
        lastOfStrip.push_back(static_cast<uint32_t>(records.size() - 1));
        if (triangles) {
            remaining = kTriangleVertices;
            done = --triangleCount == 0;
        } else {
            if (!in_ram(cursor)) return false;
            const uint32_t following = word_at(cursor);
            if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                remaining = word_at(cursor + 4);
                cursor += 8;
            } else {
                done = true;
            }
        }
    }

    const Shading mode = shading();
    const size_t count = records.size();
    const uint32_t destination = ta_list_destination(listWrite_);
    TaVertex* const inPlace = fifo_ ? nullptr : ta_native_run_vertex_space(destination, static_cast<uint32_t>(count));
    if (!inPlace && elsewhere.size() < count) elsewhere.resize(count);
    TaVertex* const out = inPlace ? inPlace : elsewhere.data();
    const float* const m = g_cpu.xf.f;
    // Row `row` of XMTRX times (x, y, z, 1).
    const auto row = [m](int r, __m128 x, __m128 y, __m128 z) {
        __m128 sum = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(m[r]), x), _mm_mul_ps(_mm_set1_ps(m[r + 4]), y));
        sum = _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(m[r + 8]), z));
        return _mm_add_ps(sum, _mm_mul_ps(_mm_set1_ps(m[r + 12]), _mm_set1_ps(1.0f)));
    };
    const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f);
    const __m128 lightX = _mm_set1_ps(light_.x), lightY = _mm_set1_ps(light_.y), lightZ = _mm_set1_ps(light_.z),
                 lightTail = _mm_mul_ps(zero, _mm_set1_ps(light_.w)), ambient = _mm_set1_ps(light_.w);
    const __m128 highX = _mm_set1_ps(highlight_.x), highY = _mm_set1_ps(highlight_.y), highZ = _mm_set1_ps(highlight_.z);
    for (size_t first = 0; first < count; first += 4) {
        const size_t lanes = std::min<size_t>(4, count - first);
        __m128 a[4], b[4];   // each record: (x, y, z, n0) and (n1, n2, u, v); missing lanes repeat the last vertex
        for (size_t i = 0; i < 4; ++i) {
            const float* record = reinterpret_cast<const float*>(records[first + std::min(i, lanes - 1)]);
            a[i] = _mm_loadu_ps(record);
            b[i] = _mm_loadu_ps(record + 4);
        }
        _MM_TRANSPOSE4_PS(a[0], a[1], a[2], a[3]);
        _MM_TRANSPOSE4_PS(b[0], b[1], b[2], b[3]);
        __m128 inverseW = _mm_div_ps(one, row(0, a[0], a[1], a[2]));
        __m128 x = _mm_mul_ps(row(1, a[0], a[1], a[2]), inverseW), y = _mm_mul_ps(row(2, a[0], a[1], a[2]), inverseW);
        __m128 intensity = one, offset = zero;
        if (mode != Shading::Constant) {
            const __m128 n0 = a[3], n1 = b[0], n2 = b[1];
            const __m128 diffuse = _mm_add_ps(
                _mm_add_ps(_mm_add_ps(_mm_mul_ps(lightX, n1), _mm_mul_ps(lightY, n2)), _mm_mul_ps(lightZ, n0)), lightTail);
            const __m128 facing = _mm_cmpgt_ps(diffuse, zero);
            intensity = _mm_or_ps(_mm_and_ps(facing, _mm_add_ps(ambient, diffuse)), _mm_andnot_ps(facing, ambient));
            // The lit loop adds (previous intensity - itself) to n0: nothing, unless an intensity is not finite.
            const __m128 difference = _mm_sub_ps(intensity, intensity);
            if (_mm_movemask_ps(_mm_cmpneq_ps(difference, zero)) != 0) return false;
            if (mode == Shading::Highlight && _mm_movemask_ps(facing) != 0) {
                const __m128 product = _mm_add_ps(
                    _mm_add_ps(_mm_add_ps(_mm_mul_ps(n1, highX), _mm_mul_ps(n2, highY)), _mm_mul_ps(n0, highZ)),
                    _mm_mul_ps(diffuse, zero));
                alignas(16) float products[4], offsets[4] = {};
                _mm_store_ps(products, product);
                const int facingLanes = _mm_movemask_ps(facing);
                for (size_t i = 0; i < lanes; ++i) {
                    if (!(facingLanes & (1 << i))) continue;
                    const int32_t index = static_cast<int32_t>(op_ftrc(products[i]));
                    if (index > kHighlightThreshold)
                        offsets[i] = load<float>(colourSource_ + (static_cast<uint32_t>(index) << 2));
                }
                offset = _mm_load_ps(offsets);
            }
        }
        __m128 u = b[2], v = b[3], unused = zero;
        _MM_TRANSPOSE4_PS(x, y, inverseW, u);              // each is now a vertex's (x, y, 1/w, u)
        _MM_TRANSPOSE4_PS(v, intensity, offset, unused);   // and its (v, intensity, offset)
        const __m128 head[4] = {x, y, inverseW, u}, tail[4] = {v, intensity, offset, unused};
        for (size_t i = 0; i < lanes; ++i) {
            TaVertex& vertex = out[first + i];
            _mm_storeu_ps(&vertex.x, head[i]);
            _mm_storel_epi64(reinterpret_cast<__m128i*>(&vertex.v), _mm_castps_si128(tail[i]));
            _mm_store_ss(reinterpret_cast<float*>(&vertex.word7), _mm_movehl_ps(tail[i], tail[i]));
            vertex.stripEnd = false;
        }
    }
    for (const uint32_t i : lastOfStrip) out[i].stripEnd = true;

    // What the original's registers hold afterwards (see the end of the loop in emit_vertices).
    if (mode != Shading::Highlight) {
        const MatrixColumns matrix;
        const auto transformed = [&](size_t i) {
            const float* v = reinterpret_cast<const float*>(records[i]);
            return matrix.transform(v[0], v[1], v[2]);
        };
        const float u = float_from(out[count - 1].u);
        if (count % 2 == 0) {
            const Vec4 t = transformed(count - 1);
            highlight_ = {t.x, t.y, mode == Shading::Lit ? u : t.z};
        } else {
            if (count > 1) highlight_ = {transformed(count - 2).x, out[count - 2].x, out[count - 2].y};
            if (mode == Shading::Lit) highlight_.z = u;
        }
    }
    cursor_ = cursor;
    if (inPlace)
        ta_native_run_vertices_written(destination, static_cast<uint32_t>(count));
    else
        submit_vertices(out, static_cast<uint32_t>(count));
    listWrite_ += static_cast<uint32_t>(count) * kBlockBytes;
    queue_ += static_cast<uint32_t>(count) * kBlockBytes;
    return true;
}

// The mesh's vertices, transformed and lit into the frame as emit_vertices_packed does it, once for all its blocks.
// Returns false, with nothing changed, when the polygon or a value is not of the usual kind.
bool ModelDrawer::transform_mesh() {
    const NativeMesh& mesh = *mesh_;
    const TaMeshSpace space = fifo_          ? ta_native_mesh_space(mesh.vertexCount)
                              : meshHasFace_ ? ta_native_run_mesh_space(mesh.vertexCount, meshHeader_)
                                             : TaMeshSpace{};
    if (!space.vertices) return false;
    static_assert(sizeof(render::Vertex) == 32 && offsetof(render::Vertex, v) == 16 && offsetof(render::Vertex, base) == 20 &&
                  offsetof(render::Vertex, offset) == 24 && offsetof(render::Vertex, fullScreen2d) == 28);
    const Shading mode = shading();
    __m128 m[16];
    for (int i = 0; i < 16; ++i) m[i] = _mm_set1_ps(g_cpu.xf.f[i]);
    // Row `r` of XMTRX times (x, y, z, 1).
    const auto row = [&m](int r, __m128 x, __m128 y, __m128 z) {
        const __m128 sum = _mm_add_ps(_mm_add_ps(_mm_mul_ps(m[r], x), _mm_mul_ps(m[r + 4], y)), _mm_mul_ps(m[r + 8], z));
        return _mm_add_ps(sum, m[r + 12]);
    };
    // Red, green and blue of four vertices as colour words: `colour` times each one's scale, clamped to 0..1 (not a
    // number: 0) and rounded to bytes.
    const __m128 zero = _mm_setzero_ps(), one = _mm_set1_ps(1.0f), full = _mm_set1_ps(255.0f), half = _mm_set1_ps(0.5f);
    const auto colour_words = [&](const __m128 colour[3], __m128 scale) {
        const auto channel = [&](__m128 value) {
            const __m128 c = _mm_min_ps(_mm_max_ps(_mm_mul_ps(value, scale), zero), one);
            return _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(c, full), half));
        };
        return _mm_or_si128(channel(colour[0]), _mm_or_si128(_mm_slli_epi32(channel(colour[1]), 8),
                                                             _mm_slli_epi32(channel(colour[2]), 16)));
    };
    const __m128 face[3] = {_mm_set1_ps(space.face[0]), _mm_set1_ps(space.face[1]), _mm_set1_ps(space.face[2])};
    const __m128 specular[3] = {_mm_set1_ps(space.offset[0]), _mm_set1_ps(space.offset[1]), _mm_set1_ps(space.offset[2])};
    const __m128i faceAlpha = _mm_set1_epi32(static_cast<int>(space.faceAlpha)),
                  offsetAlpha = _mm_set1_epi32(static_cast<int>(space.offsetAlpha));
    const __m128 lightX = _mm_set1_ps(light_.x), lightY = _mm_set1_ps(light_.y), lightZ = _mm_set1_ps(light_.z),
                 ambient = _mm_set1_ps(light_.w), lightTail = _mm_mul_ps(zero, ambient);
    const __m128 highX = _mm_set1_ps(highlight_.x), highY = _mm_set1_ps(highlight_.y), highZ = _mm_set1_ps(highlight_.z);
    __m128 nearest = zero;
    float* out = &space.vertices[0].x;
    for (size_t group = 0; group < (mesh.vertexCount + 3) / 4; ++group) {
        const NativeMesh::Vertices& in = mesh.vertices()[group];
        const __m128 px = _mm_load_ps(in.x), py = _mm_load_ps(in.y), pz = _mm_load_ps(in.z);
        __m128 inverseW = _mm_div_ps(one, row(0, px, py, pz));
        __m128 x = _mm_mul_ps(row(1, px, py, pz), inverseW), y = _mm_mul_ps(row(2, px, py, pz), inverseW);
        nearest = _mm_max_ps(nearest, inverseW);
        __m128 intensity = one, offset = zero;
        if (mode != Shading::Constant) {
            const __m128 n0 = _mm_load_ps(in.n0), n1 = _mm_load_ps(in.n1), n2 = _mm_load_ps(in.n2);
            const __m128 diffuse = _mm_add_ps(
                _mm_add_ps(_mm_add_ps(_mm_mul_ps(lightX, n1), _mm_mul_ps(lightY, n2)), _mm_mul_ps(lightZ, n0)), lightTail);
            const __m128 facing = _mm_cmpgt_ps(diffuse, zero);
            intensity = _mm_or_ps(_mm_and_ps(facing, _mm_add_ps(ambient, diffuse)), _mm_andnot_ps(facing, ambient));
            if (_mm_movemask_ps(_mm_cmpneq_ps(_mm_sub_ps(intensity, intensity), zero)) != 0) {
                ta_native_mesh_dropped(space.first);
                return false;
            }
            if (mode == Shading::Highlight && _mm_movemask_ps(facing) != 0) {
                const __m128 product = _mm_add_ps(
                    _mm_add_ps(_mm_add_ps(_mm_mul_ps(n1, highX), _mm_mul_ps(n2, highY)), _mm_mul_ps(n0, highZ)),
                    _mm_mul_ps(diffuse, zero));
                alignas(16) float products[4], offsets[4] = {};
                _mm_store_ps(products, product);
                const int facingLanes = _mm_movemask_ps(facing);
                for (size_t i = 0; i < 4; ++i) {
                    if (!(facingLanes & (1 << i))) continue;
                    const int32_t index = static_cast<int32_t>(op_ftrc(products[i]));
                    if (index > kHighlightThreshold)
                        offsets[i] = load<float>(colourSource_ + (static_cast<uint32_t>(index) << 2));
                }
                offset = _mm_load_ps(offsets);
            }
        }
        __m128 u = _mm_load_ps(in.u), v = _mm_load_ps(in.v), layer = zero;
        __m128 base = _mm_castsi128_ps(_mm_or_si128(colour_words(face, intensity), faceAlpha));
        __m128 added = zero;
        if (space.usesOffset)
            added = _mm_castsi128_ps(_mm_or_si128(mode == Shading::Highlight ? colour_words(specular, offset) : _mm_setzero_si128(),
                                                  offsetAlpha));
        _MM_TRANSPOSE4_PS(x, y, inverseW, u);      // each is now a vertex's (x, y, 1/w, u)
        _MM_TRANSPOSE4_PS(v, base, added, layer);  // and its (v, base, offset, no full-screen layer)
        const __m128 head[4] = {x, y, inverseW, u}, tail[4] = {v, base, added, layer};
        const size_t lanes = std::min<size_t>(4, mesh.vertexCount - group * 4);
        for (size_t i = 0; i < lanes; ++i, out += 8) {
            _mm_storeu_ps(out, head[i]);
            _mm_storeu_ps(out + 4, tail[i]);
        }
    }
    alignas(16) float lanes[4];
    _mm_store_ps(lanes, nearest);
    meshNearest_ = std::max(std::max(lanes[0], lanes[1]), std::max(lanes[2], lanes[3]));
    meshFirst_ = space.first;
    return true;
}

// The next block of the mesh drawn from its own form. Everything the game can see moves as in emit_vertices. Returns
// false when the block (and the rest of the mesh) has to go through that.
bool ModelDrawer::emit_mesh_block() {
    const NativeMesh& mesh = *mesh_;
    // The blocks before this one may have been clipped instead.
    while (meshBlock_ < mesh.blockCount && meshBody_ + mesh.blocks()[meshBlock_].begin < cursor_) ++meshBlock_;
    if (meshBlock_ >= mesh.blockCount || meshBody_ + mesh.blocks()[meshBlock_].begin != cursor_ ||
        (!meshReady_ && !transform_mesh())) {
        mesh_ = nullptr;
        return false;
    }
    meshReady_ = true;
    const NativeMesh::Block& block = mesh.blocks()[meshBlock_++];
    const Shading mode = shading();
    if (mode != Shading::Highlight) {   // what the original's registers hold afterwards (see emit_vertices)
        const MatrixColumns matrix;
        const auto transformed = [&](uint16_t i) {
            const NativeMesh::Vertices& v = mesh.vertices()[i / 4];
            return matrix.transform(v.x[i % 4], v.y[i % 4], v.z[i % 4]);
        };
        const float u = mesh.vertices()[block.last / 4].u[block.last % 4];
        if (block.records % 2 == 0) {
            const Vec4 t = transformed(block.last);
            highlight_ = {t.x, t.y, mode == Shading::Lit ? u : t.z};
        } else {
            if (block.records > 1) {
                const render::Vertex& before = ta_native_mesh_vertex(meshFirst_ + block.beforeLast);
                highlight_ = {transformed(block.beforeLast).x, before.x, before.y};
            }
            if (mode == Shading::Lit) highlight_.z = u;
        }
    }
    const render::MeshTriangle* const triangles = mesh.triangles() + block.firstTriangle;
    if (fifo_)
        ta_native_mesh_triangles(meshFirst_, triangles, block.triangles, meshNearest_);
    else
        ta_native_run_mesh(ta_list_destination(listWrite_),
                           {meshFirst_, mesh.vertexCount, triangles, block.triangles, meshNearest_, block.records});
    cursor_ = meshBody_ + block.end;
    listWrite_ += block.records * kBlockBytes;
    queue_ += block.records * kBlockBytes;
    return true;
}

void ModelDrawer::emit_vertices(bool triangles) {
    // A list that goes straight to the TA takes the vertices as values; the store queues are not written.
    const bool direct = direct_;
    if (direct && emit_vertices_packed(triangles)) return;
    const Shading mode = shading();
    uint32_t triangleCount = 0, remaining;
    if (triangles) {
        triangleCount = next_word();
        remaining = kTriangleVertices;
    } else {
        remaining = next_word();
    }
    if (mode == Shading::Constant && !direct) {
        put_pair(queue_ - 8, 1.0f, 0.0f);
        put_pair(queue_ + 24, 1.0f, 0.0f);
    }
    float carry = 0.0f;  // lit: the previous intensity minus itself, added to n0 (0 or NaN)
    uint32_t number = 0;
    static std::vector<TaVertex> blockVertices;   // direct: the block, submitted at its end (storage reused)
    blockVertices.clear();
    const MatrixColumns matrix;   // nothing in the loop touches the FPU registers
    for (;;) {
        const VertexRecord record = locate_vertex(cursor_);
        cursor_ = record.next;
        const VertexData vertex(record.data);
        const Vec4 t = matrix.transform(vertex.x, vertex.y, vertex.z);
        const float inverseW = 1.0f / t.x;
        ++number;

        const bool stripEnds = --remaining == 0;
        bool done = false;
        if (stripEnds) {
            if (triangles) {
                if (--triangleCount == 0)
                    done = true;
                else
                    remaining = kTriangleVertices;
            } else {
                const uint32_t following = load<uint32_t>(cursor_);
                if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                    remaining = load<uint32_t>(cursor_ + 4);
                    cursor_ += 8;
                } else {
                    done = true;
                }
            }
        }

        const uint32_t block = queue_;
        const float x = t.y * inverseW, y = t.z * inverseW;
        uint32_t control = 0;
        float intensity = 1.0f, offset = 0.0f;  // constant: the words the original leaves in the queues
        if (mode == Shading::Constant) {
            control = block + 24;
        } else {
            control = (mode == Shading::Lit && number == 1) ? block + kBlockBytes : block - kBlockBytes;
            const float n0 = (mode == Shading::Lit ? carry : 0.0f) + vertex.n0;
            const float diffuse = vector_unit::dot(light_, {vertex.n1, vertex.n2, n0, 0.0f});
            intensity = light_.w;
            if (diffuse > 0.0f) {
                intensity = intensity + diffuse;
                if (mode == Shading::Highlight) {
                    const float product = vector_unit::dot({vertex.n1, vertex.n2, n0, diffuse},
                                                           {highlight_.x, highlight_.y, highlight_.z, 0.0f});
                    const int32_t index = static_cast<int32_t>(op_ftrc(product));
                    if (index > kHighlightThreshold)
                        offset = load<float>(colourSource_ + (static_cast<uint32_t>(index) << 2));
                }
            }
            carry = intensity - intensity;
            if (!direct) put_pair(block + 24, intensity, offset);
        }
        if (direct) {
            blockVertices.push_back(
                {x, y, inverseW, vertex.u, vertex.v, float_bits(intensity), float_bits(offset), stripEnds});
            queue_ += kBlockBytes;
        } else {
            put_word_pair(block + 16, vertex.u, vertex.v);
            put_pair(block + 8, y, inverseW);
            put_pair(block + 0, t.x, x);
            bus::store<uint32_t>(block, stripEnds ? kStripEnd : control);
            finish_block(block);
        }

        // Every second vertex passes through fr8..fr11 in the original; the unlit and lit loops leave the last one
        // there (divided unless it was the final vertex; the lit loop's final step loads u into fr10).
        if (mode != Shading::Highlight) {
            const float u = float_from(vertex.u);
            if (number % 2 == 0)
                highlight_ = done ? Vec3{t.x, t.y, mode == Shading::Lit ? u : t.z} : Vec3{t.x, x, y};
            else if (done && mode == Shading::Lit)
                highlight_.z = u;
        }
        if (done) {
            if (direct) {
                submit_vertices(blockVertices.data(), static_cast<uint32_t>(blockVertices.size()));
                listWrite_ += static_cast<uint32_t>(blockVertices.size()) * kBlockBytes;
            }
            return;
        }
    }
}

// --gpu-transform: the block drawn from a cached mesh by the GPU (render/gpu_models.h, docs/13-gpu-transform.md)
// instead of transformed, lit and sent here. What the game can see moves exactly as in emit_vertices: the cursor,
// the list and queue pointers (one block per vertex) and the last vertices the loop leaves in highlight_. Returns
// false, having consumed nothing, for a block this path does not take: lists built in RAM (their parameters are
// applied later by the DMA), highlight shading, flat blocks, 16-bit texture coordinates, lists other than opaque and
// punch-through (the translucent list is sorted per triangle on the CPU).
bool ModelDrawer::emit_vertices_gpu(uint32_t flags) {
    constexpr uint32_t kOpaqueListOffset = 0, kPunchThroughListOffset = 4 << 2;
    const Shading mode = shading();
    if (!fifo_ || !direct_ || mode == Shading::Highlight || (flags & kBlockGouraud) == 0 ||
        (load<uint32_t>(kHeaderCache) & 1) != 0 ||
        (listOffset_ != kOpaqueListOffset && listOffset_ != kPunchThroughListOffset))
        return false;
    const bool triangles = (flags & kBlockTriangles) != 0;
    static std::vector<render::GpuVertex> vertices;   // reused (models are drawn on one thread)
    static std::vector<uint32_t> strips;
    vertices.clear();
    strips.clear();
    const uint32_t start = cursor_;
    uint32_t triangleCount = 0, remaining;
    if (triangles) {
        triangleCount = next_word();
        remaining = kTriangleVertices;
    } else {
        remaining = next_word();
    }
    uint32_t inStrip = 0, lastData[2] = {0, 0};
    for (bool done = false; !done;) {
        const VertexRecord record = locate_vertex(cursor_);
        cursor_ = record.next;
        const VertexData vertex(record.data);
        vertices.push_back({vertex.x, vertex.y, vertex.z, {vertex.n1, vertex.n2, vertex.n0}, float_from(vertex.u),
                            float_from(vertex.v)});
        lastData[0] = lastData[1];
        lastData[1] = record.data;
        ++inStrip;
        if (--remaining == 0) {
            strips.push_back(inStrip);
            inStrip = 0;
            if (triangles) {
                if (--triangleCount == 0)
                    done = true;
                else
                    remaining = kTriangleVertices;
            } else {
                const uint32_t following = load<uint32_t>(cursor_);
                if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                    remaining = load<uint32_t>(cursor_ + 4);
                    cursor_ += 8;
                } else {
                    done = true;
                }
            }
        }
    }
    const uint32_t count = static_cast<uint32_t>(vertices.size());
    listWrite_ += count * kBlockBytes;
    queue_ += count * kBlockBytes;
    // What emit_vertices leaves in highlight_: the last even-numbered vertex, and the final u of a lit block.
    const MatrixColumns matrix;
    const bool lit = mode == Shading::Lit;
    if (count % 2 == 0) {
        const VertexData vertex(lastData[1]);
        const Vec4 t = matrix.transform(vertex.x, vertex.y, vertex.z);
        highlight_ = {t.x, t.y, lit ? float_from(vertex.u) : t.z};
    } else {
        if (count >= 2) {
            const VertexData vertex(lastData[0]);
            const Vec4 t = matrix.transform(vertex.x, vertex.y, vertex.z);
            const float inverseW = 1.0f / t.x;
            highlight_ = {t.x, t.y * inverseW, t.z * inverseW};
        }
        if (lit) highlight_.z = float_from(VertexData(lastData[1]).u);
    }
    render::GpuDraw draw;
    draw.mesh = render::gpu_mesh_for(start, vertices, strips);
    std::memcpy(draw.matrix, g_cpu.xf.f, sizeof draw.matrix);
    draw.light[0] = light_.x;
    draw.light[1] = light_.y;
    draw.light[2] = light_.z;
    draw.light[3] = light_.w;
    draw.lit = lit;
    ta_stream_native_gpu_draw(draw);
    return true;
}

// --- Near-plane clipping --------------------------------------------------------------------------------------

// 0C0380E0: transforms and lights the vertex at the cursor and moves past it. Unlike the unclipped loops the
// intensity of an odd colour source is 1 only when the diffuse term is positive (ambient otherwise), and n0 enters
// the products as it is.
LitVertex ModelDrawer::light_vertex() {
    if (colourMesh_) return light_colour_vertex();
    const VertexRecord record = locate_vertex(cursor_);
    cursor_ = record.next;
    const VertexData vertex(record.data);
    const Vec4 t = vector_unit::transform({vertex.x, vertex.y, vertex.z, 1.0f});
    const float diffuse = vector_unit::dot(light_, {vertex.n1, vertex.n2, vertex.n0, 0.0f});
    LitVertex lit{float_bits(t.w), t.y, t.z, 1.0f / t.x, light_.w, 0.0f, record.data + 24, false, {}};
    if (diffuse > 0.0f) {
        lit.intensity = lit.intensity + diffuse;
        if (colourSource_ != 0) {
            if (colourSource_ & 1) {
                lit.intensity = 1.0f;
            } else {
                const float product = vector_unit::dot({vertex.n1, vertex.n2, vertex.n0, diffuse},
                                                       {highlight_.x, highlight_.y, highlight_.z, 0.0f});
                const int32_t index = static_cast<int32_t>(op_ftrc(product));
                if (index > kHighlightThreshold)
                    lit.offset = load<float>(colourSource_ + (static_cast<uint32_t>(index) << 2));
            }
        }
    }
    lit.behind = behind_near_plane(t.w);
    return lit;
}

// 0C040260: as light_vertex for a vertex-colour mesh. The colour scales are applied before the lighting factor here
// (green and red by their light colours first, then by ambient + diffuse / 127), unlike in the unclipped blocks.
LitVertex ModelDrawer::light_colour_vertex() {
    static const float kLitScale = float_from(0x3C010204u);   // 1 / 127
    const VertexRecord record = locate_vertex(cursor_);
    cursor_ = record.next;
    const uint32_t data = record.data;
    const Vec4 t = vector_unit::transform({load<float>(data), load<float>(data + 4), load<float>(data + 8), 1.0f});
    const uint32_t normals = load<uint32_t>(data + 12), colour = load<uint32_t>(data + 16);
    LitVertex vertex{float_bits(t.w), t.y, t.z, 1.0f / t.x, 0.0f, 0.0f, data + 24, false, {}};
    float blue = static_cast<float>(colour & 0xFF) * colourFactors_[3];
    float green = static_cast<float>((colour >> 8) & 0xFF) * colourFactors_[2];
    float red = static_cast<float>((colour >> 16) & 0xFF) * colourFactors_[1];
    if (static_cast<int8_t>(normals >> 24) > 0) {
        float scale = light_.w;
        const float diffuse = vector_unit::dot(
            {light_.x, light_.y, light_.z, 0.0f},
            {static_cast<float>(static_cast<int8_t>(normals >> 8)), static_cast<float>(static_cast<int8_t>(normals)),
             static_cast<float>(static_cast<int8_t>(normals >> 16)), 0.0f});
        if (diffuse > 0.0f) scale = scale + diffuse * kLitScale;
        red = red * scale;
        green = green * scale;
        blue = blue * scale;
    }
    vertex.colour[0] = static_cast<float>(colour >> 24) * colourFactors_[0];
    vertex.colour[1] = red;
    vertex.colour[2] = green;
    vertex.colour[3] = blue;
    vertex.behind = behind_near_plane(t.w);
    return vertex;
}

// The vertex-colour clipper's vertices go out as 64-byte parameters: 0C040320 (the vertex just lit), 0C0403C0 (a ring
// vertex, divided by w) and 0C040420 (the point where an edge meets the near plane, everything interpolated).
void ModelDrawer::submit_colour_vertex(float x, float y, float inverseW, uint32_t u, uint32_t v, const float colour[4],
                                       bool stripEnd) {
    submit_vertex64(
        {x, y, inverseW, u, v, {colour[0], colour[1], colour[2], colour[3]}, {0.0f, 0.0f, 0.0f, 0.0f}, stripEnd});
    listWrite_ += 2 * kBlockBytes;
    queue_ += 2 * kBlockBytes;
}

// 0C038180: sends a lit vertex (PCW = its store-queue address, 0xFFFFFFFF when the countdown ends the strip).
// Returns whether it ended the strip.
bool ModelDrawer::emit_lit_vertex(const LitVertex& vertex, uint32_t& remaining) {
    if (colourMesh_) {
        const bool stripEnds = --remaining == 0;
        submit_colour_vertex(vertex.x * vertex.inverseW, vertex.y * vertex.inverseW, vertex.inverseW,
                             load<uint32_t>(vertex.texCoords), load<uint32_t>(vertex.texCoords + 4), vertex.colour,
                             stripEnds);
        return stripEnds;
    }
    if (direct_) {
        const bool stripEnds = --remaining == 0;
        submit_vertex({vertex.x * vertex.inverseW, vertex.y * vertex.inverseW, vertex.inverseW,
                       load<uint32_t>(vertex.texCoords), load<uint32_t>(vertex.texCoords + 4),
                       float_bits(vertex.intensity), float_bits(vertex.offset), stripEnds});
        skip_block();
        return stripEnds;
    }
    const uint32_t block = queue_;
    put_pair(block + 24, vertex.intensity, vertex.offset);
    put_word_pair(block + 16, load<uint32_t>(vertex.texCoords), load<uint32_t>(vertex.texCoords + 4));
    put_pair(block + 8, vertex.y * vertex.inverseW, vertex.inverseW);
    bus::store<uint32_t>(block + 0, vertex.depthBits);
    bus::store<float>(block + 4, vertex.x * vertex.inverseW);
    const bool stripEnds = --remaining == 0;
    bus::store<uint32_t>(block, stripEnds ? kStripEnd : block);
    finish_block(block);
    return stripEnds;
}

// 0C0381C0: keeps a lit vertex, undivided, in ring slot `index & 3`.
void ModelDrawer::store_ring(uint32_t index, const LitVertex& vertex) const {
    if (colourMesh_) {
        ColourSlot& slot = const_cast<ColourSlot&>(colourRing_[index & 3]);
        slot = {vertex.depthBits,
                vertex.x,
                vertex.y,
                vertex.inverseW,
                load<uint32_t>(vertex.texCoords),
                load<uint32_t>(vertex.texCoords + 4),
                {vertex.colour[0], vertex.colour[1], vertex.colour[2], vertex.colour[3]}};
        return;
    }
    const uint32_t slot = ring_slot(index);
    put_pair(slot + 24, vertex.intensity, vertex.offset);
    put_word_pair(slot + 16, load<uint32_t>(vertex.texCoords), load<uint32_t>(vertex.texCoords + 4));
    put_pair(slot + 8, vertex.y, vertex.inverseW);
    store<uint32_t>(slot + 0, vertex.depthBits);
    store<float>(slot + 4, vertex.x);
}

// 0C0381E0: flat shading - the newest slot's intensity pair into the two slots before it.
void ModelDrawer::copy_colour_back(uint32_t newest) const {
    if (colourMesh_) {
        ColourSlot* ring = const_cast<ColourSlot*>(colourRing_);
        for (uint32_t back = 1; back <= 2; ++back)
            for (int i = 0; i < 4; ++i) ring[(newest - back) & 3].colour[i] = ring[newest & 3].colour[i];
        return;
    }
    const uint32_t intensity = load<uint32_t>(ring_slot(newest) + 24), offset = load<uint32_t>(ring_slot(newest) + 28);
    put_word_pair(ring_slot(newest - 1) + 24, intensity, offset);
    put_word_pair(ring_slot(newest - 2) + 24, intensity, offset);
}

// 0C038220: sends ring slot `index & 3`, now divided by w.
void ModelDrawer::emit_ring_vertex(uint32_t index, bool stripEnd) {
    if (colourMesh_) {
        const ColourSlot& slot = colourRing_[index & 3];
        submit_colour_vertex(slot.x * slot.inverseW, slot.y * slot.inverseW, slot.inverseW, slot.u, slot.v, slot.colour,
                             stripEnd);
        return;
    }
    const uint32_t slot = ring_slot(index);
    const float inverseW = load<float>(slot + 12);
    const float y = load<float>(slot + 8) * inverseW;
    const float x = load<float>(slot + 4) * inverseW;
    if (direct_) {
        submit_vertex({x, y, inverseW, load<uint32_t>(slot + 16), load<uint32_t>(slot + 20), load<uint32_t>(slot + 24),
                       load<uint32_t>(slot + 28), stripEnd});
        skip_block();
        return;
    }
    const uint32_t block = queue_;
    put_word_pair(block + 24, load<uint32_t>(slot + 24), load<uint32_t>(slot + 28));
    put_word_pair(block + 16, load<uint32_t>(slot + 16), load<uint32_t>(slot + 20));
    put_pair(block + 8, y, inverseW);
    bus::store<uint32_t>(block + 0, load<uint32_t>(slot + 0));
    bus::store<float>(block + 4, x);
    bus::store<uint32_t>(block, stripEnd ? kStripEnd : block);
    finish_block(block);
}

// 0C038260: sends the point where the edge from slot `from` to slot `to` meets the near plane: everything is
// interpolated at t = (limit - depth_from) / (depth_to - depth_from) (the limit with the flag bit as it is), x and y
// are multiplied by the near z, which is also the point's 1/w. Its PCW is 0xF0000000 at the end of the strip,
// otherwise the queue address + 4.
void ModelDrawer::emit_near_point(uint32_t from, uint32_t to, bool stripEnd) {
    if (colourMesh_) {
        const ColourSlot &a = colourRing_[from & 3], &b = colourRing_[to & 3];
        const float fromDepth = float_from(a.depthBits), toDepth = float_from(b.depthBits);
        const float t = (float_from(clipWord_) - fromDepth) / (toDepth - fromDepth);
        const uint32_t nearZBits = frame_.near_z();
        const float nearZ = float_from(nearZBits);
        const auto lerp = [t](float start, float end) { return t * (end - start) + start; };
        const float x = lerp(a.x, b.x) * nearZ, y = lerp(a.y, b.y) * nearZ;
        const float u = lerp(float_from(a.u), float_from(b.u)), v = lerp(float_from(a.v), float_from(b.v));
        const float colour[4] = {lerp(a.colour[0], b.colour[0]), lerp(a.colour[1], b.colour[1]),
                                 lerp(a.colour[2], b.colour[2]), lerp(a.colour[3], b.colour[3])};
        submit_colour_vertex(x, y, nearZ, float_bits(u), float_bits(v), colour, stripEnd);
        return;
    }
    const uint32_t a = ring_slot(from), b = ring_slot(to);
    const float fromDepth = load<float>(a), toDepth = load<float>(b);
    const float t = (float_from(clipWord_) - fromDepth) / (toDepth - fromDepth);
    const uint32_t nearZBits = frame_.near_z();
    const float nearZ = float_from(nearZBits);
    const auto lerp = [t, a, b](uint32_t offset) {
        const float start = load<float>(a + offset);
        return t * (load<float>(b + offset) - start) + start;
    };
    if (direct_) {
        const float intensity = lerp(24), offset = lerp(28);
        const float u = lerp(16), v = lerp(20);
        const float y = lerp(8), x = lerp(4);
        submit_vertex({x * nearZ, y * nearZ, nearZ, float_bits(u), float_bits(v), float_bits(intensity),
                       float_bits(offset), stripEnd});
        skip_block();
        return;
    }
    const uint32_t block = queue_;
    const float intensity = lerp(24), offset = lerp(28);
    put_pair(block + 24, intensity, offset);
    const float u = lerp(16), v = lerp(20);
    put_pair(block + 16, u, v);
    bus::store<uint32_t>(block + 12, nearZBits);
    const float y = lerp(8), x = lerp(4);
    bus::store<float>(block + 8, y * nearZ);
    bus::store<float>(block + 4, x * nearZ);
    bus::store<uint32_t>(block, stripEnd ? kEdgePointStripEnd : block + 4);
    finish_block(block);
}

// 0C038460: one bit per vertex of the triangle at the cursor (first vertex in bit 2), set when it is behind the
// near plane. Only the positions are transformed; the cursor does not move.
uint32_t ModelDrawer::triangle_behind_bits() const {
    uint32_t record = cursor_, bits = 0;
    for (uint32_t i = 0; i < kTriangleVertices; ++i) {
        const VertexRecord where = locate_vertex(record);
        record = where.next;
        const Vec4 t = vector_unit::transform(
            {load<float>(where.data), load<float>(where.data + 4), load<float>(where.data + 8), 1.0f});
        bits = (bits << 1) | (behind_near_plane(t.w) ? 1u : 0u);
    }
    return bits;
}

// 0C037E60: a strip crossing the near plane. Vertices in front are sent as they come; behind ones are only
// transformed and skipped. At every change of side the last three vertices are lit into the ring (slots by vertex
// number) and, by the sides of those three (history bit 0 = newest, 1 = behind), the strip is continued with ring
// vertices and near-plane points - with repeated vertices to keep the strip's winding. The first three vertices
// are read without looking at the countdown (a strip has at least three).
void ModelDrawer::clip_strip() {
    enum class Step { Start, InFront, Behind, SideChanged, Next, Continue, StripEnd };
    uint32_t remaining = next_word();
    uint32_t newest = 0;  // number of the newest vertex: its ring slot is newest & 3
    uint32_t history = 0;
    LitVertex vertex{};
    Step step = Step::Start;
    const auto push = [&history](bool behind) { history = (history << 1) | (behind ? 1u : 0u); };
    for (;;) {
        switch (step) {
            case Step::Start:
                newest = 0;
                history = 0;
                vertex = light_vertex();
                push(vertex.behind);
                if (vertex.behind) {
                    remaining -= 2;  // the first two vertices are counted here
                    newest = 1;
                    vertex = light_vertex();
                    push(vertex.behind);
                    if (vertex.behind) {
                        step = Step::Behind;
                        break;
                    }
                    // The first vertex behind, the second in front.
                    store_ring(1, vertex);
                    step_back();
                    step_back();
                    store_ring(0, light_vertex());
                    newest = 1;
                    emit_near_point(0, 1, false);
                    emit_ring_vertex(1, false);
                    step_forward();
                    step = Step::Next;
                    break;
                }
                newest = 1;
                emit_lit_vertex(vertex, remaining);
                vertex = light_vertex();
                push(vertex.behind);
                if (vertex.behind) {
                    // The first vertex in front (sent), the second behind.
                    --remaining;
                    store_ring(1, vertex);
                    step_back();
                    step_back();
                    store_ring(0, light_vertex());
                    newest = 1;
                    emit_near_point(0, 1, false);
                    step_forward();
                    step = Step::Next;
                    break;
                }
                newest = 2;
                emit_lit_vertex(vertex, remaining);
                step = Step::InFront;
                break;

            case Step::InFront:
                vertex = light_vertex();
                push(vertex.behind);
                if (vertex.behind) {
                    step = Step::SideChanged;
                    break;
                }
                ++newest;
                step = emit_lit_vertex(vertex, remaining) ? Step::StripEnd : Step::InFront;
                break;

            case Step::Behind: {
                VertexRecord current = locate_vertex(cursor_);
                cursor_ = current.next;
                for (;;) {
                    const Vec4 t = vector_unit::transform({load<float>(current.data), load<float>(current.data + 4),
                                                           load<float>(current.data + 8), 1.0f});
                    const VertexRecord following = locate_vertex(cursor_);
                    const bool behind = behind_near_plane(t.w);
                    ++newest;
                    push(behind);
                    if (!behind) {
                        step_back();
                        vertex = light_vertex();
                        step = Step::SideChanged;
                        break;
                    }
                    if (--remaining == 0) {
                        step = Step::StripEnd;
                        break;
                    }
                    current = following;
                    cursor_ = following.next;
                }
                break;
            }

            case Step::SideChanged:
                // `vertex` is vertex `newest`; the two before it are lit again from the model.
                store_ring(newest, vertex);
                step_back();
                step_back();
                step_back();
                newest -= 2;
                store_ring(newest, light_vertex());
                newest += 1;
                store_ring(newest, light_vertex());
                step_forward();
                newest += 1;
                if (clipWord_ & kClipFlag) copy_colour_back(newest);
                step = Step::Continue;
                break;

            case Step::Next:
                ++newest;
                vertex = light_vertex();
                push(vertex.behind);
                store_ring(newest, vertex);
                if (clipWord_ & kClipFlag) copy_colour_back(newest);
                step = Step::Continue;
                break;

            case Step::Continue: {
                const uint32_t k = newest;
                bool stripEnds = false;
                switch (history & 7) {
                    case 0b010:  // in front, behind, in front
                        emit_ring_vertex(k, false);
                        emit_near_point(k - 1, k, false);
                        stripEnds = --remaining == 0;
                        emit_ring_vertex(k, stripEnds);
                        step = stripEnds ? Step::StripEnd : Step::Next;
                        break;
                    case 0b011:  // in front, behind, behind: close the strip and skip
                        emit_near_point(k - 2, k, true);
                        step = (--remaining == 0) ? Step::StripEnd : Step::Behind;
                        break;
                    case 0b100:  // behind, in front, in front: back to sending vertices as they come
                        emit_near_point(k - 2, k, false);
                        emit_ring_vertex(k - 1, false);
                        stripEnds = --remaining == 0;
                        emit_ring_vertex(k, stripEnds);
                        if (stripEnds) {
                            step = Step::StripEnd;
                        } else {
                            ++newest;
                            step = Step::InFront;
                        }
                        break;
                    case 0b101:  // behind, in front, behind
                        stripEnds = --remaining == 0;
                        emit_near_point(k - 1, k, stripEnds);
                        step = stripEnds ? Step::StripEnd : Step::Next;
                        break;
                    case 0b110:  // behind, behind, in front: the winding decides on one extra point
                        if (k & 1) {
                            emit_near_point(k - 1, k, false);
                            emit_near_point(k - 2, k, false);
                            emit_near_point(k - 1, k, false);
                        } else {
                            emit_near_point(k - 2, k, false);
                            emit_near_point(k - 1, k, false);
                        }
                        stripEnds = --remaining == 0;
                        emit_ring_vertex(k, stripEnds);
                        step = stripEnds ? Step::StripEnd : Step::Next;
                        break;
                    default:  // in front, in front, behind (the table sends 000 and 111 here too)
                        emit_near_point(k - 2, k, false);
                        emit_ring_vertex(k - 1, false);
                        stripEnds = --remaining == 0;
                        emit_near_point(k - 1, k, stripEnds);
                        step = stripEnds ? Step::StripEnd : Step::Next;
                        break;
                }
                break;
            }

            case Step::StripEnd: {
                const uint32_t following = load<uint32_t>(cursor_);
                if (static_cast<int32_t>(following) > 0 && (following & kBlockContinues)) {
                    remaining = load<uint32_t>(cursor_ + 4);
                    cursor_ += 8;
                    step = Step::Start;
                    break;
                }
                clipWord_ |= kClipFlag;
                return;
            }
        }
    }
}

// 0C038300: independent triangles crossing the near plane. A triangle wholly in front is sent as it is, one wholly
// behind is skipped; otherwise its three vertices are lit into slots 0..2 and sent as a short strip of the vertices
// in front and the near-plane points of its crossing edges (bit 2 = first vertex behind).
void ModelDrawer::clip_triangles() {
    uint32_t triangles = next_word();
    do {
        const uint32_t behind = triangle_behind_bits();
        if (behind == 0) {
            uint32_t remaining = kTriangleVertices;
            for (uint32_t i = 0; i < kTriangleVertices; ++i) emit_lit_vertex(light_vertex(), remaining);
        } else if (behind == 7) {
            for (uint32_t i = 0; i < kTriangleVertices; ++i) step_forward();
        } else {
            for (uint32_t slot = 0; slot < kTriangleVertices; ++slot) store_ring(slot, light_vertex());
            if (clipWord_ & kClipFlag) copy_colour_back(2);
            switch (behind) {
                case 0b001:
                    emit_ring_vertex(0, false);
                    emit_ring_vertex(1, false);
                    emit_near_point(0, 2, false);
                    emit_near_point(1, 2, true);
                    break;
                case 0b010:
                    emit_ring_vertex(0, false);
                    emit_near_point(0, 1, false);
                    emit_ring_vertex(2, false);
                    emit_near_point(1, 2, true);
                    break;
                case 0b011:
                    emit_ring_vertex(0, false);
                    emit_near_point(0, 1, false);
                    emit_near_point(0, 2, true);
                    break;
                case 0b100:
                    emit_near_point(0, 1, false);
                    emit_ring_vertex(1, false);
                    emit_near_point(0, 2, false);
                    emit_ring_vertex(2, true);
                    break;
                case 0b101:
                    emit_near_point(0, 1, false);
                    emit_ring_vertex(1, false);
                    emit_near_point(1, 2, true);
                    break;
                default:  // 0b110
                    emit_near_point(0, 2, false);
                    emit_near_point(1, 2, false);
                    emit_ring_vertex(2, true);
                    break;
            }
        }
    } while (--triangles != 0);
    clipWord_ |= kClipFlag;
}

// The original's stack: 64 bytes of frame below the 48 bytes of pushed registers.
void draw_model(uint32_t model, uint32_t parameters, float fade) {
    vector_unit::require_single_moves("model drawer entered with FPSCR.SZ=1");
    const SavedRegisters saved;
    GuestFrame stack(DrawFrame::kBytes + kSavedBytes);
    saved.push_image(stack[DrawFrame::kBytes]);
    ModelDrawer drawer{DrawFrame(stack[0])};
    drawer.set_up(model, parameters, fade);
    drawer.draw_meshes();
}

}  // namespace

// model_draw_routine_default @0C037720: the drawer at full opacity (it sets fr4 = 1 and runs into 0C037722).
void model_draw_routine_default(uint32_t model, uint32_t parameters) { draw_model(model, parameters, 1.0f); }

// model_draw_routine_faded @0C037722: the drawer with the caller's fade; below 1 the meshes go to the translucent
// list and their face colour alpha is multiplied by it.
void model_draw_routine_faded(uint32_t model, uint32_t parameters, float fade) { draw_model(model, parameters, fade); }

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C037720, model_draw_routine_default, game::gfx::model_draw_routine_default)
VS2_GAME_FUNCTION(0x0C037722, model_draw_routine_faded, game::gfx::model_draw_routine_faded)
