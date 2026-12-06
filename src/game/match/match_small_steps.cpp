// Small match helpers: the presentation jump stub, the active object's model draw, the sprite layer allocation from
// the match position table, the per-frame snapshot of the players' positions and the finish routine's counters.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxOptions = 12;
constexpr uint32_t kCtxPlayers = 196;      // player record pointers
constexpr uint32_t kWorldBall = 14488;     // world: pointer to the ball's current sample (x +8, y +12, z +16)

}  // namespace

// match_enter_presentation_thunk: a jump to match_menu_cursor_step with the registers as they are.
uint32_t enter_presentation_thunk() {
    constexpr uint32_t kMenuCursorStep = 0x0C110668;
    return tail_call_game<uint32_t>(kMenuCursorStep);
}

// match_draw_active_object_unit (object): loads the current matrix (the back bank) with the identity rotation and the
// ball sample's position as translation (the matrix's last row, xf3/xf7/xf11/xf15, is kept), then tail-calls
// model_draw_index_unit with the object's model index (+4).
void draw_active_object_unit(uint32_t object, ContextPointer context) {
    constexpr uint32_t kDrawModelUnit = 0x0C1145A6;  // model_draw_index_unit(index)
    constexpr uint32_t kSamplePosition = 8, kObjectModel = 4;
    // The original pushes r4 for the frchg block and pops it before the jump.
    store<uint32_t>(g_cpu.r[15] - 4, object);
    const uint32_t position = load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall) + kSamplePosition;
    float* const m = g_cpu.xf.f;
    m[12] = load<float>(position);
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[13] = load<float>(position + 4);
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[14] = load<float>(position + 8);
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    tail_call_game<void>(kDrawModelUnit, load<uint32_t>(object + kObjectModel));
}

// match_alloc_sprite_layer (layer, x, row, column): sprite_layer_alloc(1, layer, x, frame) with the frame the s16 at
// 0x0C17B44C + 6 * row + 2 * column (row signed, the others as bytes); returns the sprite.
uint32_t alloc_sprite_layer(uint32_t layer, uint32_t x, uint32_t row, uint32_t column) {
    constexpr uint32_t kSpriteAlloc = 0x0C122798;  // sprite_layer_alloc(kind, layer, x, frame)
    constexpr uint32_t kFrameTable = 0x0C17B44C, kRowBytes = 6, kColumnBytes = 2, kKind = 1;
    const uint32_t entry = kFrameTable + kRowBytes * static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(row))) +
                           kColumnBytes * (column & 0xFF);
    return tail_call_game<uint32_t>(kSpriteAlloc, kKind, layer & 0xFF, x & 0xFF,
                                    static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(entry))));
}

// match_copy_side_byte_to_slot: copies the match state's byte +176 to 0C2E4736, the 22 players' x/z (+1136/+1144) to
// the float pairs at 0C2E4764 and their +44 words (as halfwords) to 0C2E4738, and the ball sample's x/z to 0C2E4814.
void copy_side_byte_to_slot(ContextPointer context) {
    constexpr uint32_t kStateByte = 176, kSideByte = 0x0C2E4736;
    constexpr uint32_t kPositions = 0x0C2E4764, kAngles = 0x0C2E4738, kBallPosition = 0x0C2E4814;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144, kPlayerAngle = 44;
    constexpr uint32_t kSampleX = 8, kSampleZ = 16;
    constexpr uint32_t kPlayerBytes = 88;  // 22 pointers
    store<uint8_t>(kSideByte, load<uint8_t>(load<uint32_t>(context.address + kCtxState) + kStateByte));
    uint32_t positions = kPositions, angles = kAngles;
    for (uint32_t offset = 0;;) {
        const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + offset);
        offset += 4;
        store<uint32_t>(positions, load<uint32_t>(player + kPlayerX));
        store<uint32_t>(positions + 4, load<uint32_t>(player + kPlayerZ));
        positions += 8;
        store<uint16_t>(angles, static_cast<uint16_t>(load<uint32_t>(player + kPlayerAngle)));
        angles += 2;
        if (offset >= kPlayerBytes) break;
        loop_back_edge(0x0C0C850E);
    }
    const auto ball = [&]() {
        return load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall);
    };
    store<uint32_t>(kBallPosition, load<uint32_t>(ball() + kSampleX));
    store<uint32_t>(kBallPosition + 4, load<uint32_t>(ball() + kSampleZ));
}

// match_finish_state_block: by the options record's (context +12) byte +8: 0 counts up its word +0 and the word +0
// of the 36-byte side block chosen by its s8 +10 (blocks from +36); 1 counts up its words +4, +36 and +72.
void finish_state_block(ContextPointer context) {
    constexpr uint32_t kMode = 8, kSide = 10, kSideBlocks = 36, kSideBlockBytes = 36;
    const auto options = [&]() { return load<uint32_t>(context.address + kCtxOptions); };
    const auto count_up = [](uint32_t address) { store<uint32_t>(address, load<uint32_t>(address) + 1); };
    const uint8_t mode = load<uint8_t>(options() + kMode);
    if (mode == 0) {
        count_up(options());
        const uint32_t record = options();
        const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(record + kSide)));
        count_up(record + kSideBlocks + kSideBlockBytes * side);
    } else if (mode == 1) {
        count_up(options() + 4);
        count_up(options() + 36);
        count_up(options() + 72);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0A777A, match_enter_presentation_thunk, game::match::enter_presentation_thunk)
VS2_GAME_FUNCTION(0x0C0CBFAE, match_draw_active_object_unit, game::match::draw_active_object_unit)
VS2_GAME_FUNCTION(0x0C109730, match_alloc_sprite_layer, game::match::alloc_sprite_layer)
VS2_GAME_FUNCTION(0x0C0C84FC, match_copy_side_byte_to_slot, game::match::copy_side_byte_to_slot)
VS2_GAME_FUNCTION(0x0C0ABCF4, match_finish_state_block, game::match::finish_state_block)
