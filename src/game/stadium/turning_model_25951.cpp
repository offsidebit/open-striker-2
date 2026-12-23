// The stadium's turning centrepiece (models 25951, 26669 and 26670) with its lamp model, the two sides' team numbers
// and the five arms that swing around it.
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "libc/runtime.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kDrawModel = 0x0C1145A6;     // model_draw_index_unit(id)
constexpr uint32_t kShowNumber = 0x0C0FA66E;    // hud_show_number_2d(value, layout, axis, digits, spacing)
constexpr uint32_t kTranslate = 0x0C029F60;     // gfx_mtx_translate(vector)

constexpr uint32_t kCtxOptions = 12, kCtxClock = 52;
constexpr uint32_t kOptionSides = 36, kOptionSideSize = 36, kSideTeamNumber = 18;
constexpr uint32_t kClockSideOrder = 84;        // word of the match clock record: 1 puts side 1 first
constexpr uint32_t kRecordFrames = 20;          // word of the stadium record: counts up

// One swinging arm.
constexpr uint32_t kArms = 0x0C17A6D0, kArmBytes = 12, kArmCount = 5;
constexpr uint32_t kArmSpeed = 0, kArmHeading = 2, kArmTilt = 4, kArmPosition = 8;  // s8, u16, u16, vector pointer
constexpr uint32_t kArmModel = 25916;

uint32_t side_team_number(ContextPointer context, uint32_t side) {
    const uint32_t options = load<uint32_t>(context.address + kCtxOptions);
    return load<uint8_t>(options + kOptionSides + kOptionSideSize * side + kSideTeamNumber);
}

}  // namespace

// stadium_draw_unit_25951 @0C0FCAD4(record): everything turns with the record's frame counter, 8/65536 of a turn a
// frame. The lamp model changes every 40 frames, in a round of four (0C17A68C).
void draw_unit_25951(uint32_t record, ContextPointer context) {
    constexpr uint32_t kLampModels = 0x0C17A68C;  // s16
    constexpr uint32_t kFirstNumber = 0x0C17A644, kSecondNumber = 0x0C17A650, kDigits = 0x0C17A630;
    constexpr float kSpacing = 2.75f;
    math::require_single_moves("stadium_draw_unit_25951 with FPSCR.SZ=1");
    const GuestFrame frame(36);  // r8 to r13, fr15, pr and macl
    const auto face = [&] {
        gfx::vector_unit::load_identity();
        math::rotate_current_y(load<uint32_t>(record + kRecordFrames) << 3);
    };

    face();
    for (uint32_t model : {25951u, 26669u, 26670u}) call_game(kDrawModel, model);
    const uint32_t lamp = game_udiv(load<uint32_t>(record + kRecordFrames), 40) & 3;
    call_game(kDrawModel, static_cast<int32_t>(load<int16_t>(kLampModels + 2 * lamp)));

    const bool sideOneFirst = load<uint32_t>(load<uint32_t>(context.address + kCtxClock) + kClockSideOrder) == 1;
    call_game(kTranslate, kFirstNumber);
    call_game(kShowNumber, side_team_number(context, sideOneFirst ? 1 : 0), 0u, 0u, kDigits, kSpacing);
    face();
    call_game(kTranslate, kSecondNumber);
    call_game(kShowNumber, side_team_number(context, sideOneFirst ? 0 : 1), 0u, 0u, kDigits, kSpacing);

    for (uint32_t arm = kArms; arm < kArms + kArmCount * kArmBytes; arm += kArmBytes) {
        face();
        call_game(kTranslate, load<uint32_t>(arm + kArmPosition));
        const uint32_t swing = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(arm + kArmSpeed))) *
                               load<uint32_t>(record + kRecordFrames);
        math::rotate_current_y(swing + load<uint16_t>(arm + kArmHeading));
        math::rotate_current_x(load<uint16_t>(arm + kArmTilt));
        call_game(kDrawModel, kArmModel);
    }
}

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FCAD4, stadium_draw_unit_25951, game::stadium::draw_unit_25951)
