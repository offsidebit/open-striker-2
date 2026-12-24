// The modifier-volume emitter: turns a model's meshes into tile-accelerator modifier-volume triangles, written
// through the SH-4 store queues into the opaque modifier volume list.
//
// Pipeline (one call emits one model):
//   1. Set-up: a 32-byte frame on the game's stack keeps |model scale| (the scale is then reset to 1), the
//      screen-edge margins, the viewport size and three words of the parameter block: the volume's polygon
//      control word, its ISP word (replaced by the culling bits of the last opened volume) and the "last polygon"
//      ISP word. The near limit (+12) and the near z (+32) come from the same block.
//   2. Per mesh: the bounding sphere is transformed and tested against the near limit and the four screen edges:
//      culled, in front, or crossing the near plane. An accepted mesh may open a volume: a 32-byte global parameter
//      {control word, culling} - as long as the caller's volume count lasts.
//   3. Its blocks are strips or independent triangles. Every triangle is one 64-byte parameter: control word,
//      then corners A (+4), B (+16) and C (+28), each {x / w, y / w, 1 / w}. A strip is cut into triangles that
//      keep their orientation by alternating which of A and C the older vertex takes, and the store queue is used
//      as a sliding window: the two corners a triangle shares with the next one stay in the queue and only the new
//      corner is written before the next flush.
//   4. A mesh crossing the near plane is clipped vertex by vertex against it: the edges that cross it get a point
//      on the plane (coordinates multiplied by the near z, which is also that point's 1/w), and, when the caller
//      asks for closed volumes, the first such point of the volume is held and every later pair of plane points
//      makes a triangle with it - a fan that caps the volume on the near plane.
//   5. A volume is closed by moving its last triangle 64 bytes further and putting two global parameters in front
//      of it, the second one with the "last polygon" ISP word (the hardware needs it right before a volume's last
//      triangle). A volume that got no triangle is taken back instead (clipped meshes only).
//   6. The list's write pointer is stored back.
//
// The original (0C03B860 with the helpers 0C03C280..0C03C468) is one hand-written routine that keeps its state in
// registers across the helpers and switches FPSCR.SZ to move vertices as register pairs. Here the state is the
// members of ModifierVolumeEmitter and the helpers are its methods; only the entry is bound. Its stack holds the
// pushed registers and the 32-byte frame: the same image is left there.
//
// Data formats (offsets in bytes):
//   parameter block: +0 volume control word, +4 volume ISP word, +8 "last polygon" ISP word (the volume
//     instruction in bits 31..29: inside or outside the last polygon), +12 near limit (float bits), +32 near z
//     (float bits).
//   model: a 24-byte header, then meshes.
//   mesh: +0 word (zero ends the model), +16 bounding sphere (x, y, z, radius), +76 body size, +80 body: blocks,
//     ended by a word <= 0 that is the next mesh's word +0.
//   block: flags (> 0), count, vertex records. Flags bits 0-1: culling mode of an opened volume, also the first
//     vertex number (winding); the first block of a mesh is a strip unless bit 3 is set; a following block
//     continues with the same kind when bit 7 is set, otherwise it is a strip when bit 4 is set.
//   vertex record: 32 bytes {x, y, z, ...} with bit 0 of the first word set, or 8 bytes {word with bit 0 clear,
//     offset} sharing the 32-byte record at record + 8 + offset.
//
// The transform matrix (XMTRX) gives w in row 0, the screen x and y before the division in rows 1 and 2 and the
// view depth in row 3 (negative in front of the camera); a vertex is in front of the near plane when the limit is
// above its depth.
#include <cstdint>
#include <cstring>
#include <utility>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

using vector_unit::Vec4;

// --- Game data ------------------------------------------------------------------------------------------------

constexpr uint32_t kModelScale = 0x0C20E1A8;            // float; read, then reset to 1
constexpr uint32_t kEdgeMarginX = 0x0C1AD5B8;           // float margins of the screen-edge tests, per unit radius
constexpr uint32_t kEdgeMarginY = 0x0C1AD5BC;
constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kViewportX0 = 0x0C18A8BC, kViewportY0 = 0x0C18A8C0;
constexpr uint32_t kHeaderMasks = 0x0C1BED74;           // its sign flips the culling mode (mirrored geometry)
constexpr uint32_t kListAddresses = 0x0C20F398;         // pointer to the TA lists' write pointers (one per type)
constexpr uint32_t kModifierVolumeList = 4;             // byte offset of list type 1, opaque modifier volumes

// --- Hardware ---------------------------------------------------------------------------------------------------

constexpr uint32_t kStoreQueueBase = 0xE0000000;
constexpr uint32_t kStoreQueueOffsetMask = 0x03FFFFFF;
constexpr uint32_t kBlockBytes = 32;                    // one store-queue flush; a global parameter
constexpr uint32_t kTriangleBytes = 64;                 // one modifier-volume triangle parameter
constexpr uint32_t kTriangleControl = 0xFFFFFFFF;       // vertex parameter, end of strip
constexpr uint32_t kVolumeBit = 0x40;                   // PCW bit 6: this global parameter heads the last polygon
constexpr uint32_t kCullingShift = 27;                  // ISP word bits 28..27

// Corners of a triangle parameter (the offset of its x; y and 1/w follow).
constexpr uint32_t kCornerA = 4, kCornerB = 16, kCornerC = 28;

// Block flags.
constexpr uint32_t kBlockCulling = 0x3;
constexpr uint32_t kFirstBlockTriangles = 0x08;
constexpr uint32_t kBlockStrip = 0x10;
constexpr uint32_t kBlockContinues = 0x80;

// Vertex records.
constexpr uint32_t kInlineVertex = 1;
constexpr uint32_t kInlineVertexBytes = 32, kSharedVertexBytes = 8;

// The clip word: the near limit's float bits, whose lowest bit is reused as "the mesh crosses the near plane".
constexpr uint32_t kClipFlag = 1;

// A held cap point word with this value means "none" (and in the y word: closed volumes not asked for).
constexpr uint32_t kNoPoint = 0xFFFFFFFF;

float float_from(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// The corner a vertex takes by its number: odd ones C, even ones A. The two corners of a strip's newest edge swap
// with every vertex, which keeps the triangles' orientation.
uint32_t corner_for(uint32_t number) { return (number & 1) ? kCornerC : kCornerA; }

// A corner {x, y, z} written from the top down, as the original's single moves do.
void put_corner(uint32_t address, float x, float y, float z) {
    bus::store<float>(address + 8, z);
    bus::store<float>(address + 4, y);
    bus::store<float>(address + 0, x);
}

// A corner written as two register pairs (64-bit moves, the first register at the lower address): {y, z} first,
// then {lead, x} - `lead` lands on the word before the corner (the control word for A, B's z for C) and is
// overwritten before the block is flushed.
void put_corner_pairs(uint32_t address, float lead, float x, float y, float z) {
    bus::store<float>(address + 4, y);
    bus::store<float>(address + 8, z);
    bus::store<float>(address - 4, lead);
    bus::store<float>(address + 0, x);
}

// Where a vertex record's data is (its first three words are x, y, z).
uint32_t vertex_data(uint32_t record) {
    if (load<uint32_t>(record) & kInlineVertex) return record;
    return record + kSharedVertexBytes + load<uint32_t>(record + 4);
}

// The 32-byte frame on the game's stack.
class EmitFrame : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kBytes = 32;

    float scale_magnitude() const { return load<float>(at(0)); }       // |model scale|
    float edge_margin_x() const { return load<float>(at(4)); }
    float edge_margin_y() const { return load<float>(at(8)); }
    float viewport_width() const { return load<float>(at(12)); }
    float viewport_height() const { return load<float>(at(16)); }
    uint32_t volume_control() const { return load<uint32_t>(at(20)); }
    uint32_t volume_isp() const { return load<uint32_t>(at(24)); }    // culling of the last opened volume
    uint32_t last_polygon_isp() const { return load<uint32_t>(at(28)); }
    void set_volume_isp(uint32_t isp) const { bus::store<uint32_t>(at(24), isp); }

    uint32_t word(uint32_t offset) const { return at(offset); }
};

// The prologue pushes above the frame, from the lowest address: pr, r8..r14, fr12..fr15 (single moves).
constexpr uint32_t kPushedBytes = 48;
void push_image(uint32_t lowest) {
    store<uint32_t>(lowest, g_cpu.pr);
    for (uint32_t i = 0; i < 7; ++i) store<uint32_t>(lowest + 4 + 4 * i, g_cpu.r[8 + i]);
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(lowest + 32 + 4 * i, g_cpu.fr.u[12 + i]);
}

// A vertex as the clipping paths keep it in a register quadruple: view depth, x and y not yet divided, and 1/w.
// The same registers then carry the corner just computed in x, y and inverseW (its z).
struct ClipVertex {
    float depth, x, y, inverseW;
};

enum class BlockKind { Strip, Triangles };

// The sides of the near plane the last two vertices of a clipped strip (or the first two of a triangle) are on.
enum class Sides { FrontFront, FrontBehind, BehindFront, BehindBehind };

class ModifierVolumeEmitter {
public:
    ModifierVolumeEmitter(EmitFrame frame, uint32_t lastHeader) : frame_(frame), lastHeader_(lastHeader) {}

    void set_up(uint32_t model, uint32_t parameters, uint32_t capPoint, uint32_t volumes);
    void emit_model();

private:
    uint32_t next_word() {
        const uint32_t word = load<uint32_t>(cursor_);
        cursor_ += 4;
        return word;
    }
    // The vertex record at the cursor through XMTRX: {w, x, y, depth}.
    Vec4 transform_vertex() {
        const uint32_t record = cursor_;
        cursor_ += (load<uint32_t>(record) & kInlineVertex) ? kInlineVertexBytes : kSharedVertexBytes;
        const uint32_t data = vertex_data(record);
        return vector_unit::transform({load<float>(data), load<float>(data + 4), load<float>(data + 8), 1.0f});
    }
    // The word at the cursor is the next mesh's word +0 (zero ends the model); the cursor moves to its sphere.
    bool next_mesh_follows() {
        const uint32_t word = load<uint32_t>(cursor_);
        cursor_ += 16;
        return word != 0;
    }

    // Meshes and volumes.
    bool emit_mesh();
    bool skip_mesh(uint32_t mesh);
    void open_volume(uint32_t flags);
    void close_volume();
    bool next_block(BlockKind& kind, uint32_t& flags);
    bool caps_enabled() const { return capY_ != kNoPoint; }
    bool cap_pending() const { return caps_enabled() && capX_ == kNoPoint; }

    // Meshes in front of the near plane.
    bool emit_unclipped(BlockKind kind, uint32_t flags);
    void unclipped_strip(uint32_t flags);
    void unclipped_triangles(uint32_t flags);
    void put_projected(uint32_t corner, const Vec4& v);
    void finish_projected_triangle(const Vec4& v, float& x, float& y, float& inverseW);

    // Meshes crossing the near plane.
    bool emit_clipped(BlockKind kind, uint32_t flags);
    void clipped_strip(uint32_t flags);
    void clipped_triangles(uint32_t flags);
    Sides start_clipped_pair(bool triangles);
    bool finish_clipped_triangle(Sides sides, bool pending);
    ClipVertex take_clip_vertex();
    bool take_newest();
    bool in_front(const ClipVertex& v) const { return limit_ > v.depth; }
    ClipVertex near_point(const ClipVertex& from, const ClipVertex& to) const;
    void put_divided_pair(uint32_t corner, const ClipVertex& v);
    void put_divided(uint32_t corner, const ClipVertex& v);
    void put_output(uint32_t number) const;
    void near_pair_to_corner();
    void near_newest_to_corner();
    void emit_newest_as_b();
    void emit_near_newest_as_b();
    void emit_near_pair_as_b();
    void emit_older_as_b();
    void emit_cap_as_b();
    void emit_cap_triangle(uint32_t number);
    void hold_cap_point() {
        capY_ = float_bits(out_.y);
        capX_ = float_bits(out_.x);
    }
    // The strip moves on by one vertex: the two vertices swap places (the newest has just replaced the older one).
    void swap_pair() {
        std::swap(older_, newer_);
        out_ = newer_;
    }
    // Corner B completes a triangle: the second block is sent first, the new corner written (from the top down) and
    // the first block sent; the queue moves to the next triangle.
    void begin_b() {
        queue_ += kBlockBytes;
        flush_half(queue_);
    }
    // Where a flush of the queue block at `queueAddress` lands: the list's destination with that block's offset.
    uint32_t destination(uint32_t queueAddress) const {
        return ta_list_destination((listWrite_ & ~kStoreQueueOffsetMask) | (queueAddress & kStoreQueueOffsetMask));
    }
    // Native submission: the parameters are taken from the queue words at the moment the original flushes them.
    bool native() const { return fifo_ || ram_; }
    void submit_header(uint32_t queueAddress) const {
        const uint32_t* q = g_sq[(queueAddress >> 5) & 1];
        const TaHeader header{q[0], q[1], q[2], q[3], false, {}};
        if (fifo_)
            ta_native_header_direct(header);
        else
            ta_native_list_header(destination(queueAddress), header);
    }
    // The triangle whose first block is the queue block at `queueAddress` (the second block follows it).
    static TaTriangle queued_triangle(uint32_t queueAddress) {
        const uint32_t* a = g_sq[(queueAddress >> 5) & 1];
        const uint32_t* b = g_sq[((queueAddress + kBlockBytes) >> 5) & 1];
        const uint32_t words[9] = {a[1], a[2], a[3], a[4], a[5], a[6], a[7], b[0], b[1]};
        TaTriangle triangle;
        for (int i = 0; i < 9; ++i) std::memcpy(&triangle.corner[i / 3][i % 3], &words[i], 4);
        return triangle;
    }
    void submit_triangle(uint32_t queueAddress) const {
        if (fifo_)
            ta_native_triangle_direct(queued_triangle(queueAddress));
        else
            ta_native_list_triangle(destination(queueAddress), queued_triangle(queueAddress));
    }
    // A header flushed from the queue block at `queueAddress`.
    void flush_header(uint32_t queueAddress) const {
        if (native())
            submit_header(queueAddress);
        else
            mem_pref(queueAddress);
    }
    // The flush that completes a triangle (the first block's), whose second block the original flushed first.
    void flush_triangle(uint32_t queueAddress) const {
        if (native())
            submit_triangle(queueAddress & ~(kBlockBytes - 1));
        else
            mem_pref(queueAddress);
    }
    // A flush that only the byte path needs (the triangle goes out whole at its completing flush).
    void flush_half(uint32_t queueAddress) const {
        if (!native()) mem_pref(queueAddress);
    }
    void end_b(uint32_t x, uint32_t y, uint32_t z) {
        const uint32_t corner = queue_ - kBlockBytes + kCornerB;
        bus::store<uint32_t>(corner + 8, z);
        queue_ += kBlockBytes;
        bus::store<uint32_t>(corner + 4, y);
        listWrite_ += kTriangleBytes;
        bus::store<uint32_t>(corner + 0, x);
        flush_triangle(corner);
    }
    void end_b_with_output() { end_b(float_bits(out_.x), float_bits(out_.y), float_bits(out_.inverseW)); }

    EmitFrame frame_;
    uint32_t cursor_ = 0;           // read position in the model
    uint32_t listWrite_ = 0;        // the list's write pointer
    uint32_t queue_ = 0;            // store-queue address of the current triangle (or global parameter)
    bool fifo_ = false, ram_ = false;   // the list goes to the TA or is built in RAM: native submission
    uint32_t listTable_ = 0;
    uint32_t lastHeader_;           // queue address right after the open volume's global parameter
    uint32_t clipWord_ = 0;         // near limit bits + flag
    uint32_t nearZBits_ = 0;
    uint32_t volumesToOpen_ = 0;
    uint32_t capY_ = kNoPoint;      // the held cap point (bits); y == kNoPoint: no caps
    uint32_t capX_ = kNoPoint;      // x == kNoPoint (with caps): no point held yet
    uint32_t number_ = 0;           // vertex number: picks the corners
    uint32_t remaining_ = 0;        // vertices (strips: after the first two) or triangles left in the block
    float limit_ = 0.0f;            // near limit of a clipped mesh (flag cleared)
    ClipVertex older_{}, newer_{};  // the last two vertices (clipped paths)
    ClipVertex out_{};              // the newest vertex, then the corner just computed
};

// --- Set-up ---------------------------------------------------------------------------------------------------

void ModifierVolumeEmitter::set_up(uint32_t model, uint32_t parameters, uint32_t capPoint, uint32_t volumes) {
    constexpr uint32_t kModelHeaderBytes = 24, kSphereOffset = 16;
    constexpr uint32_t kSignBit = 0x80000000u;
    volumesToOpen_ = volumes;
    // (The original also divides 1 by the scale here and never uses the quotient.)
    store<uint32_t>(frame_.word(0), load<uint32_t>(kModelScale) & ~kSignBit);
    store<float>(kModelScale, 1.0f);
    store<uint32_t>(frame_.word(4), load<uint32_t>(kEdgeMarginX));
    store<uint32_t>(frame_.word(12), load<uint32_t>(kViewportWidth));
    store<uint32_t>(frame_.word(8), load<uint32_t>(kEdgeMarginY));
    store<uint32_t>(frame_.word(16), load<uint32_t>(kViewportHeight));
    store<uint32_t>(frame_.word(20), load<uint32_t>(parameters + 0));
    store<uint32_t>(frame_.word(24), load<uint32_t>(parameters + 4));
    store<uint32_t>(frame_.word(28), load<uint32_t>(parameters + 8));
    clipWord_ = load<uint32_t>(parameters + 12);
    nearZBits_ = load<uint32_t>(parameters + 32);

    listTable_ = load<uint32_t>(kListAddresses);
    listWrite_ = load<uint32_t>(listTable_ + kModifierVolumeList);
    // Until a volume is opened, the held x word is what the queue address computation left in its register.
    capX_ = listWrite_ & kStoreQueueOffsetMask;
    capY_ = capPoint;
    queue_ = kStoreQueueBase | capX_;
    const bool native = ta_native_enabled();
    fifo_ = native && ta_fifo_list(listWrite_);
    ram_ = native && ta_ram_list(listWrite_);
    cursor_ = model + kModelHeaderBytes + kSphereOffset;
}

void ModifierVolumeEmitter::emit_model() {
    bool meshFollows = true;
    for (;;) {
        while (meshFollows) meshFollows = emit_mesh();
        // The end of the model. A volume still open (the count ran out, or none was to be opened) is closed here -
        // unless nothing was emitted after its global parameter, which is then taken back from the list.
        if (volumesToOpen_++ != 0) break;
        cursor_ -= 16;
        if (queue_ == lastHeader_) {
            if (ram_) ta_native_list_drop_header(destination(queue_));
            listWrite_ -= kBlockBytes;
            break;
        }
        close_volume();
        meshFollows = next_mesh_follows();     // reads the model's end word again
    }
    store<uint32_t>(listTable_ + kModifierVolumeList, listWrite_);
}

// --- Meshes and volumes -----------------------------------------------------------------------------------------

// The mesh whose sphere is at the cursor. Returns whether another mesh follows.
bool ModifierVolumeEmitter::emit_mesh() {
    const uint32_t mesh = cursor_ - 16;
    const Vec4 centre =
        vector_unit::transform({load<float>(mesh + 16), load<float>(mesh + 20), load<float>(mesh + 24), 1.0f});
    const float radius = load<float>(mesh + 28) * frame_.scale_magnitude();

    // The sphere against the near limit. The limit still carries the flag bit when the previous mesh set it and was
    // then culled (accepted meshes clear it). The far side is depth + R - R - R, computed in that order.
    const float limit = float_from(clipWord_);
    const float nearSide = centre.w + radius;
    const float farSide = (nearSide - radius) - radius;
    clipWord_ &= ~kClipFlag;
    if (nearSide > limit) {
        clipWord_ += kClipFlag;                                     // crosses the near plane ...
        if (farSide > limit) return skip_mesh(mesh);                // ... or lies entirely behind it
    }

    // The four screen edges, in screen units times w.
    const float w = centre.x;
    const float negativeRadius = -radius;
    const float left = frame_.edge_margin_x() * negativeRadius;
    const float dx = centre.y - load<float>(kViewportX0) * w;
    const float top = frame_.edge_margin_y() * negativeRadius;
    if (!(dx > left)) return skip_mesh(mesh);
    const float dy = centre.z - load<float>(kViewportY0) * w;
    if (!(dy > top)) return skip_mesh(mesh);
    const float right = frame_.viewport_width() * w - left;
    if (dx > right) return skip_mesh(mesh);
    const float bottom = frame_.viewport_height() * w - top;
    if (dy > bottom) return skip_mesh(mesh);

    cursor_ = mesh + 80;
    const uint32_t flags = next_word();
    if (volumesToOpen_ != 0) open_volume(flags);
    const bool crossesNearPlane = (clipWord_ & kClipFlag) != 0;
    clipWord_ &= ~kClipFlag;
    const BlockKind kind = (flags & kFirstBlockTriangles) ? BlockKind::Triangles : BlockKind::Strip;
    remaining_ = next_word();
    if (!crossesNearPlane) return emit_unclipped(kind, flags & kBlockCulling);
    limit_ = float_from(clipWord_);
    return emit_clipped(kind, flags & kBlockCulling);
}

bool ModifierVolumeEmitter::skip_mesh(uint32_t mesh) {
    cursor_ = mesh + 80 + load<uint32_t>(mesh + 76);
    return next_mesh_follows();
}

// A global parameter {volume control word, culling} opens a volume. The culling mode comes from the block flags
// only for open volumes (no caps asked for), flipped for mirrored geometry; closed volumes are not culled.
void ModifierVolumeEmitter::open_volume(uint32_t flags) {
    const uint32_t masks = load<uint32_t>(kHeaderMasks);
    uint32_t culling = 0;
    if (capY_ == kNoPoint) {
        culling = flags & kBlockCulling;
        if (static_cast<int32_t>(masks) < 0) culling ^= 1;
    }
    const uint32_t isp = culling << kCullingShift;
    bus::store<uint32_t>(queue_, frame_.volume_control());
    listWrite_ += kBlockBytes;
    bus::store<uint32_t>(queue_ + 4, isp);
    flush_header(queue_);
    queue_ += kBlockBytes;
    frame_.set_volume_isp(isp);
    lastHeader_ = queue_;
    capX_ = kNoPoint;
    --volumesToOpen_;
}

// The last triangle is still in both store queues: it is sent once more 64 bytes further on, and the two blocks
// where it was get a global parameter each - the second with the "last polygon" ISP word. The queue words 2..7
// are left as they are (a global parameter ignores them).
void ModifierVolumeEmitter::close_volume() {
    const uint32_t next = queue_;
    flush_half(next);
    const uint32_t control = frame_.volume_control();
    listWrite_ += kTriangleBytes;
    const uint32_t isp = frame_.volume_isp();
    const uint32_t lastPolygonIsp = frame_.last_polygon_isp() | isp;
    // In a list built in RAM the two global parameters below overwrite the last triangle where it was sent first, and it
    // follows them.
    const TaTriangle last = queued_triangle(next);
    if (ram_)
        ta_native_list_drop_triangle(destination(next));
    else
        flush_triangle(next);  // sent again, 64 bytes further on
    if (!native()) mem_pref(next + kBlockBytes);
    bus::store<uint32_t>(next - 64, control);
    bus::store<uint32_t>(next - 60, isp);
    flush_header(next - 64);
    bus::store<uint32_t>(next - 32, control | kVolumeBit);
    bus::store<uint32_t>(next - 28, lastPolygonIsp);
    flush_header(next - 32);
    if (ram_) ta_native_list_triangle(destination(next), last);
    queue_ = next + kTriangleBytes;
    capX_ = lastPolygonIsp;  // the original leaves this word in the held point's x register
}

// After a block: a word > 0 is the next block's flags (then its count). Returns false at the end of the mesh.
bool ModifierVolumeEmitter::next_block(BlockKind& kind, uint32_t& flags) {
    flags = load<uint32_t>(cursor_);
    if (static_cast<int32_t>(flags) <= 0) return false;
    cursor_ += 4;
    remaining_ = next_word();
    if (!(flags & kBlockContinues)) kind = (flags & kBlockStrip) ? BlockKind::Strip : BlockKind::Triangles;
    return true;
}

// --- Meshes in front of the near plane --------------------------------------------------------------------------

// The mesh's blocks; then its volume is closed if it opened one. Returns whether another mesh follows.
bool ModifierVolumeEmitter::emit_unclipped(BlockKind kind, uint32_t flags) {
    do {
        if (kind == BlockKind::Strip)
            unclipped_strip(flags);
        else
            unclipped_triangles(flags);
        queue_ += kTriangleBytes;
        listWrite_ += kTriangleBytes;
    } while (next_block(kind, flags));
    if (volumesToOpen_ != 0) close_volume();
    return next_mesh_follows();
}

// A projected vertex {w, x, y, depth} into corner A or C, divided, as two register pairs led by w.
void ModifierVolumeEmitter::put_projected(uint32_t corner, const Vec4& v) {
    const float inverseW = 1.0f / v.x;
    put_corner_pairs(queue_ + corner, v.x, v.y * inverseW, v.z * inverseW, inverseW);
}

// The third vertex into corner B, and the triangle is sent (its second block first).
void ModifierVolumeEmitter::finish_projected_triangle(const Vec4& v, float& x, float& y, float& inverseW) {
    inverseW = 1.0f / v.x;
    flush_half(queue_ + kBlockBytes);
    y = v.z * inverseW;
    x = v.y * inverseW;
    put_corner(queue_ + kCornerB, x, y, inverseW);
    flush_triangle(queue_ + kCornerB);
}

// 0C03BA68: a strip of `count` vertices as count - 2 triangles. After the first two corners every vertex completes
// a triangle in B and is then copied into the corner of the next triangle that its oldest vertex had.
void ModifierVolumeEmitter::unclipped_strip(uint32_t flags) {
    remaining_ -= 2;
    number_ = flags + 1;
    put_projected(corner_for(number_), transform_vertex());
    put_projected(corner_for(number_ + 1), transform_vertex());
    bus::store<uint32_t>(queue_, kTriangleControl);
    for (;;) {
        ++number_;
        const Vec4 v = transform_vertex();
        const bool last = --remaining_ == 0;
        float x, y, inverseW;
        finish_projected_triangle(v, x, y, inverseW);
        if (last) return;
        put_corner(queue_ + corner_for(number_ + 1), x, y, inverseW);
        queue_ += kTriangleBytes;
        listWrite_ += kTriangleBytes;
    }
}

// 0C03BB88: `count` independent triangles; the vertex number advances by two per triangle, so all of them get the
// same corners.
void ModifierVolumeEmitter::unclipped_triangles(uint32_t flags) {
    number_ = flags + 1;
    for (;;) {
        put_projected(corner_for(number_), transform_vertex());
        put_projected(corner_for(number_ + 1), transform_vertex());
        bus::store<uint32_t>(queue_, kTriangleControl);
        ++number_;
        const Vec4 v = transform_vertex();
        const bool last = --remaining_ == 0;
        float x, y, inverseW;
        finish_projected_triangle(v, x, y, inverseW);
        if (last) return;
        queue_ += kTriangleBytes;
        listWrite_ += kTriangleBytes;
        ++number_;
    }
}

// --- Meshes crossing the near plane -----------------------------------------------------------------------------
//
// Each triangle is emitted as its corners become known, so a triangle's corners come from the vertices in front
// and from the points where its edges meet the near plane (the part behind is dropped; a triangle cut to a
// quadrilateral becomes two). With caps, every pair of plane points also makes a triangle with the held point.

bool ModifierVolumeEmitter::emit_clipped(BlockKind kind, uint32_t flags) {
    do {
        if (kind == BlockKind::Strip)
            clipped_strip(flags);
        else
            clipped_triangles(flags);
    } while (next_block(kind, flags));
    if (volumesToOpen_ != 0) {
        if (queue_ != lastHeader_) {
            close_volume();
        } else {
            if (ram_) ta_native_list_drop_header(destination(queue_));
            queue_ -= kBlockBytes;  // nothing behind the volume's global parameter: take it back
            listWrite_ -= kBlockBytes;
        }
    }
    return next_mesh_follows();
}

ClipVertex ModifierVolumeEmitter::take_clip_vertex() {
    const Vec4 t = transform_vertex();
    return {t.w, t.y, t.z, 1.0f / t.x};
}

// 0C03C280: the next vertex of the block becomes the newest and is counted down. Returns whether it is in front.
bool ModifierVolumeEmitter::take_newest() {
    ++number_;
    out_ = take_clip_vertex();
    --remaining_;
    return in_front(out_);
}

// The point where the edge from `to` to `from` meets the near plane: t = (limit - depth_to) / (depth_from -
// depth_to), x and y interpolated from `to` and multiplied by the near z, which is also the point's 1/w. (The depth
// word left in the registers is not used again.)
ClipVertex ModifierVolumeEmitter::near_point(const ClipVertex& from, const ClipVertex& to) const {
    const float t = (limit_ - to.depth) / (from.depth - to.depth);
    const float nearZ = float_from(nearZBits_);
    const float y = t * (from.y - to.y) + to.y;
    const float x = t * (from.x - to.x) + to.x;
    return {to.depth, x * nearZ, y * nearZ, nearZ};
}

// A vertex in front, divided, into corner A or C as two register pairs led by its depth.
void ModifierVolumeEmitter::put_divided_pair(uint32_t corner, const ClipVertex& v) {
    out_ = {v.depth, v.x * v.inverseW, v.y * v.inverseW, v.inverseW};
    put_corner_pairs(queue_ + corner, out_.depth, out_.x, out_.y, out_.inverseW);
}

// 0C03C3C4 (the newer vertex) and 0C03C400 (the older one): a vertex divided into corner A or C.
void ModifierVolumeEmitter::put_divided(uint32_t corner, const ClipVertex& v) {
    out_ = {out_.depth, v.x * v.inverseW, v.y * v.inverseW, v.inverseW};
    put_corner(queue_ + corner, out_.x, out_.y, out_.inverseW);
}

// 0C03C30C: the corner just computed into A or C, by the opposite rule (even numbers C, odd ones A).
void ModifierVolumeEmitter::put_output(uint32_t number) const {
    put_corner(queue_ + corner_for(number + 1), out_.x, out_.y, out_.inverseW);
}

// 0C03C2B0: the near-plane point of the edge between the two last vertices into A or C.
void ModifierVolumeEmitter::near_pair_to_corner() {
    out_ = near_point(older_, newer_);
    put_corner(queue_ + corner_for(number_), out_.x, out_.y, out_.inverseW);
}

// 0C03C41C: the near-plane point between the older and the newest vertex into A or C (the opposite corner); the
// newest replaces the older.
void ModifierVolumeEmitter::near_newest_to_corner() {
    const ClipVertex point = near_point(older_, out_);
    older_ = out_;
    out_ = point;
    put_corner(queue_ + corner_for(number_ + 1), out_.x, out_.y, out_.inverseW);
}

// 0C03C2EC: the newest vertex (in front), divided, completes the triangle in B; it replaces the older one.
void ModifierVolumeEmitter::emit_newest_as_b() {
    begin_b();
    older_ = out_;
    out_.y = out_.y * out_.inverseW;
    out_.x = out_.x * out_.inverseW;
    end_b_with_output();
}

// 0C03C32C: the near-plane point between the older and the newest vertex completes the triangle in B; the newest
// replaces the older.
void ModifierVolumeEmitter::emit_near_newest_as_b() {
    begin_b();
    const ClipVertex point = near_point(older_, out_);
    older_ = out_;
    out_ = point;
    end_b_with_output();
}

// 0C03C36C: the near-plane point between the two last vertices completes the triangle in B.
void ModifierVolumeEmitter::emit_near_pair_as_b() {
    begin_b();
    out_ = near_point(older_, newer_);
    end_b_with_output();
}

// 0C03C3E0: the older vertex, divided, completes the triangle in B.
void ModifierVolumeEmitter::emit_older_as_b() {
    begin_b();
    out_ = {out_.depth, older_.x * older_.inverseW, older_.y * older_.inverseW, older_.inverseW};
    end_b_with_output();
}

// 0C03C458: the held cap point completes the triangle in B.
void ModifierVolumeEmitter::emit_cap_as_b() {
    begin_b();
    end_b(capX_, capY_, nearZBits_);
}

// 0C03C3A8: the held cap point into A or C completes a cap triangle, which is sent (second block first).
void ModifierVolumeEmitter::emit_cap_triangle(uint32_t number) {
    const uint32_t corner = queue_ + corner_for(number);
    bus::store<uint32_t>(corner + 8, nearZBits_);
    queue_ += kBlockBytes;
    bus::store<uint32_t>(corner + 4, capY_);
    listWrite_ += kTriangleBytes;
    flush_half(queue_);
    queue_ += kBlockBytes;
    bus::store<uint32_t>(corner + 0, capX_);
    flush_triangle(corner);
}

// The first two vertices of a clipped strip or triangle: those in front go into A or C; an edge crossing the near
// plane gets its point (held as the cap point when one is pending). The triangles' path does not write the
// control word when both are behind.
Sides ModifierVolumeEmitter::start_clipped_pair(bool triangles) {
    older_ = take_clip_vertex();
    newer_ = take_clip_vertex();
    if (in_front(older_)) {
        put_divided_pair(corner_for(number_), older_);
        if (in_front(newer_)) {
            put_divided_pair(corner_for(number_ + 1), newer_);
            bus::store<uint32_t>(queue_, kTriangleControl);
            return Sides::FrontFront;
        }
        ++number_;
        near_pair_to_corner();
        --number_;
        bus::store<uint32_t>(queue_, kTriangleControl);
        if (cap_pending()) hold_cap_point();
        return Sides::FrontBehind;
    }
    if (in_front(newer_)) {
        put_divided_pair(corner_for(number_ + 1), newer_);
        near_pair_to_corner();
        bus::store<uint32_t>(queue_, kTriangleControl);
        if (cap_pending()) hold_cap_point();
        return Sides::BehindFront;
    }
    if (!triangles) bus::store<uint32_t>(queue_, kTriangleControl);
    return Sides::BehindBehind;
}

// 0C03BC8C: a strip crossing the near plane, vertex by vertex, by the sides of its last two vertices and the newest
// one. The states are the original's loops; the two same-side ones exist with and without a pending cap point
// (`pending` is decided when such a state is entered: from the first pair, or false after a change of side).
void ModifierVolumeEmitter::clipped_strip(uint32_t flags) {
    remaining_ -= 2;
    number_ = flags + 1;
    Sides sides = start_clipped_pair(false);
    bool pending = cap_pending();
    for (;;) {
        const bool front = take_newest();
        switch (sides) {
            case Sides::FrontFront:
                if (front) {
                    emit_newest_as_b();
                    if (remaining_ == 0) return;
                    put_output(number_);
                    swap_pair();
                    break;
                }
                emit_near_newest_as_b();
                put_output(number_);
                emit_near_pair_as_b();
                if (pending)
                    hold_cap_point();
                else if (caps_enabled())
                    emit_cap_triangle(number_);
                if (remaining_ == 0) return;
                put_output(number_);
                if (!pending && caps_enabled()) put_divided(corner_for(number_), newer_);
                swap_pair();
                sides = Sides::FrontBehind;
                break;
            case Sides::FrontBehind:
                if (front) {
                    emit_newest_as_b();
                    put_output(number_);
                    emit_near_pair_as_b();
                    if (caps_enabled()) emit_cap_triangle(number_ + 1);
                    if (remaining_ == 0) return;
                    put_output(number_ + 1);
                    if (caps_enabled()) put_divided(corner_for(number_ + 1), older_);
                    swap_pair();
                    sides = Sides::BehindFront;
                    break;
                }
                emit_near_newest_as_b();
                if (caps_enabled()) emit_cap_triangle(number_ + 1);
                if (remaining_ == 0) return;
                swap_pair();
                sides = Sides::BehindBehind;
                pending = false;
                break;
            case Sides::BehindFront:
                if (front) {
                    emit_near_newest_as_b();
                    if (caps_enabled()) emit_cap_triangle(number_);
                    put_output(number_);
                    if (caps_enabled()) put_divided(corner_for(number_), newer_);
                    emit_older_as_b();
                    if (remaining_ == 0) return;
                    put_output(number_);
                    swap_pair();
                    sides = Sides::FrontFront;
                    pending = false;
                    break;
                }
                older_ = out_;
                emit_near_pair_as_b();
                if (caps_enabled()) emit_cap_triangle(number_);
                if (remaining_ == 0) return;
                put_output(number_);
                if (caps_enabled()) put_divided(corner_for(number_), newer_);
                swap_pair();
                sides = Sides::FrontBehind;
                break;
            case Sides::BehindBehind:
                if (!front) {
                    older_ = newer_;
                    newer_ = out_;
                    if (remaining_ == 0) return;
                    break;
                }
                near_newest_to_corner();
                near_pair_to_corner();
                if (pending) hold_cap_point();
                emit_older_as_b();
                if (!pending && caps_enabled()) emit_cap_as_b();
                if (remaining_ == 0) return;
                put_output(number_);
                swap_pair();
                sides = Sides::BehindFront;
                break;
        }
    }
}

// 0C03BFCC: independent triangles crossing the near plane, one at a time; the vertex number advances by two per
// triangle.
void ModifierVolumeEmitter::clipped_triangles(uint32_t flags) {
    number_ = flags + 1;
    for (;;) {
        const Sides sides = start_clipped_pair(true);
        if (finish_clipped_triangle(sides, cap_pending())) return;
    }
}

// The third vertex of a clipped triangle. Returns whether it was the block's last triangle.
bool ModifierVolumeEmitter::finish_clipped_triangle(Sides sides, bool pending) {
    const bool front = take_newest();
    switch (sides) {
        case Sides::FrontFront:
            if (front) {
                emit_newest_as_b();
                break;
            }
            emit_near_newest_as_b();
            put_output(number_);
            emit_near_pair_as_b();
            if (pending)
                hold_cap_point();
            else if (caps_enabled())
                emit_cap_triangle(number_);
            break;
        case Sides::FrontBehind:
            if (front) {
                emit_newest_as_b();
                put_output(number_);
                emit_near_pair_as_b();
            } else {
                emit_near_newest_as_b();
            }
            if (caps_enabled()) emit_cap_triangle(number_ + 1);
            break;
        case Sides::BehindFront:
            if (front) {
                emit_near_newest_as_b();
                if (caps_enabled()) emit_cap_triangle(number_);
                put_output(number_);
                if (caps_enabled()) put_divided(corner_for(number_), newer_);
                emit_older_as_b();
                break;
            }
            older_ = out_;
            emit_near_pair_as_b();
            if (caps_enabled()) emit_cap_triangle(number_);
            break;
        case Sides::BehindBehind:
            if (!front) break;
            near_newest_to_corner();
            near_pair_to_corner();
            if (pending) hold_cap_point();
            emit_older_as_b();
            if (!pending && caps_enabled()) emit_cap_as_b();
            break;
    }
    ++number_;
    return remaining_ == 0;
}

}  // namespace

// model_emit_modifier_volume @0C03B860: emits the model's meshes as modifier-volume triangles into the opaque
// modifier volume list (the caller has aimed the store queues at the list's memory). `capPoint` 0xFFFFFFFF asks
// for open volumes (block culling modes, no caps), any other value for volumes closed at the near plane; `volumes`
// is how many meshes open a volume of their own, the last one being closed at the end of the model.
void model_emit_modifier_volume(uint32_t model, uint32_t parameters, uint32_t capPoint, uint32_t volumes) {
    vector_unit::require_single_moves("modifier-volume emitter entered with FPSCR.SZ=1");
    // With `volumes` 0 no global parameter is written, and the end of the model compares the queue address with
    // the caller's r11 (a hidden input: the original never sets that register on this path).
    const uint32_t callerLastHeader = g_cpu.r[11];
    GuestFrame stack(EmitFrame::kBytes + kPushedBytes);
    push_image(stack[EmitFrame::kBytes]);
    ModifierVolumeEmitter emitter{EmitFrame(stack[0]), callerLastHeader};
    emitter.set_up(model, parameters, capPoint, volumes);
    emitter.emit_model();
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03B860, model_emit_modifier_volume, game::gfx::model_emit_modifier_volume)
