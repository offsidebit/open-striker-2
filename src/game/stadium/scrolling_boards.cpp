// Stadium boards whose texture scrolls: every 900 frames the texture coordinate of their quads moves on by half a
// texture, over the first 180 of those frames, so a board alternates between the two halves of its texture.
//
// A stadium object's kind byte picks a table of quad groups (12 groups for kind 8, 4 otherwise). Each group names a
// model of the model table and lists its board quads by the distance in words from the previous quad's last
// vertex (the first from the model's +20); the quad's four vertices are 32 bytes apart and the first word of each
// is the coordinate rewritten here. A per-quad byte shifts that quad by another half texture.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kModelTable = 0x0C302CCC;    // u32 model address per model index
constexpr uint32_t kDrawModel = 0x0C11462A;     // model_draw_index_saved_mtx(model index)

// One 12-byte group of board quads.
class QuadGroup : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kSize = 12;
    int32_t quad_count() const { return load<int8_t>(at(0)); }
    bool reversed() const { return load<int8_t>(at(1)) != 0; }      // the quad's far edge comes first
    int32_t model() const { return load<int16_t>(at(2)); }           // index into the model table
    // s8 per quad, non-zero: shifted by another half texture.
    bool shifted(int32_t quad) const {
        return load<int8_t>(load<uint32_t>(at(4)) + static_cast<uint32_t>(quad)) != 0;
    }
    // s16 per quad: words from the previous quad's last vertex to this quad's first.
    int32_t skip_words(int32_t quad) const {
        return load<int16_t>(load<uint32_t>(at(8)) + 2 * static_cast<uint32_t>(quad));
    }
};

// The compiler's unsigned-to-float conversion: converted as signed, then 2^32 added when the top bit is set.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (static_cast<int32_t>(value) < 0) result = result + 0x1p32f;
    return result;
}

// Stores a vertex coordinate and sets the lowest bit of the stored word, as the original does to every one.
void store_marked(uint32_t address, float value) {
    store<float>(address, value);
    store<uint32_t>(address, load<uint32_t>(address) | 1u);
}

}  // namespace

// stadium_scroll_board_textures @0C0FBE5E: rewrites the texture coordinate of every board quad of `object` from its
// timer (+24, a frame count) and draws each group's model, except for objects of kind 5. Within a cycle of 1800
// frames the scroll is 0 for the first half and 0.5 for the second, plus a ramp of 0.5 over the first 180 frames
// of each half; a quad's near edge gets -scroll, its far edge -(scroll + 0.5), both less the quad's half-texture
// shift.
void scroll_board_textures(uint32_t object) {
    constexpr uint32_t kKind = 0, kTimer = 24;
    constexpr uint8_t kKindMany = 8, kKindNotDrawn = 5;
    constexpr uint32_t kGroupsMany = 0x0C176AD0, kGroupsKind5 = 0x0C173E88, kGroupsOther = 0x0C178C34;
    constexpr int32_t kCountMany = 12, kCountFew = 4;
    constexpr uint32_t kCycle = 1800, kHalfCycle = 900, kRampFrames = 180;
    constexpr float kHalf = 0.5f, kRampLength = 180.0f;
    constexpr uint32_t kFirstVertex = 20, kVertexStride = 32;

    const uint32_t time = game_umod(load<uint32_t>(object + kTimer), kCycle);
    const uint8_t kind = load<uint8_t>(object + kKind);
    uint32_t groups = kind == kKindMany ? kGroupsMany : kind == kKindNotDrawn ? kGroupsKind5 : kGroupsOther;
    const int32_t groupCount = kind == kKindMany ? kCountMany : kCountFew;

    float scroll = unsigned_to_float(game_udiv(time, kHalfCycle)) * kHalf;
    const uint32_t intoHalf = game_umod(time, kHalfCycle);
    if (intoHalf >= kRampFrames) {
        scroll = scroll + kHalf;
    } else {
        scroll = kHalf * (unsigned_to_float(intoHalf) / kRampLength) + scroll;
    }
    const float nearEdge = -scroll;
    const float farEdge = -(scroll + kHalf);

    // Saved r8..r13, fr13..fr15 and pr.
    GuestFrame frame(40);
    for (int32_t g = 0; g < groupCount; ++g, groups += QuadGroup::kSize) {
        const QuadGroup group(groups);
        uint32_t vertex = load<uint32_t>(kModelTable + 4 * static_cast<uint32_t>(group.model())) + kFirstVertex;
        for (int32_t quad = 0; quad < group.quad_count(); ++quad) {
            vertex += 4 * static_cast<uint32_t>(group.skip_words(quad));
            const float shift = group.shifted(quad) ? kHalf : 0.0f;
            const float far = farEdge - shift, near = nearEdge - shift;
            const bool reversed = group.reversed();
            const float first = reversed ? far : near, second = reversed ? near : far;
            store_marked(vertex, first);
            vertex += kVertexStride;
            store_marked(vertex, first);
            vertex += kVertexStride;
            store_marked(vertex, second);
            vertex += kVertexStride;
            store_marked(vertex, second);
        }
        if (load<uint8_t>(object + kKind) != kKindNotDrawn) call_game(kDrawModel, group.model());
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FBE5E, stadium_scroll_board_textures, game::stadium::scroll_board_textures)
