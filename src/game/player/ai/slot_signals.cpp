// Two small AI decisions read off the caller's "current object" (r14), a ContextPointer whose fields are named by
// offset because what that record is has not been established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntryTable = 0x0C192EC8;   // 44-byte rows indexed by the first word of a side's entry
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kEntryMaskC = 36, kEntryMaskD = 40;
constexpr uint32_t kContextMask = 60;          // word: the masks above are tested against it and against +68
constexpr uint32_t kContextOtherMask = 68;     // word
constexpr uint32_t kContextEntries = 92;       // per side: word address of a record whose first word indexes the table

constexpr uint32_t kTrackPos = 0x0C071DB2;     // match_track_pos(world, index, out x, out z)

}  // namespace

// ai_slot_action_code @0C0A4804: action code for a side (0 or 1) from its table entry's masks. Mask C selects 1 or 2 (2
// when the second context mask also meets it), mask D selects -1 or -2 the same way and wins when it applies; the
// second side gets the opposite sign.
int32_t slot_action_code(uint32_t side, ContextPointer context) {
    constexpr uint32_t kSecondSide = 1;
    const uint32_t entry_word = load<uint32_t>(context.address + kContextEntries + 4 * side);
    const auto entry = [&]() { return kEntryTable + kEntrySize * load<uint32_t>(entry_word); };

    const auto mask = [&](uint32_t field) { return load<uint32_t>(entry() + field); };
    const auto context_word = [&](uint32_t field) { return load<uint32_t>(context.address + field); };
    int32_t code = 0;
    if ((mask(kEntryMaskC) & context_word(kContextMask)) != 0) {
        code = (mask(kEntryMaskC) & context_word(kContextOtherMask)) != 0 ? 2 : 1;
    }
    if ((mask(kEntryMaskD) & context_word(kContextMask)) != 0) {
        code = (mask(kEntryMaskD) & context_word(kContextOtherMask)) != 0 ? -2 : -1;
    }
    if (side == kSecondSide) code = -code;
    return code;
}

// ai_near_track_point @0C0A3A10: for a pair {subject, controller record} whose controller type byte is 20, 1 when the
// subject is close to the controller's track point: the track point is the entry `lead` steps ahead (lead = the
// controller's float +116 minus the subject's float +1184, at least 1) and the test is distance / lead < 1.4 /
// float(+116) + 0.6.
int32_t near_track_point(uint32_t pair, ContextPointer context) {
    constexpr uint32_t kPairSubject = 0, kPairController = 4;
    constexpr uint32_t kControllerTeam = 628;
    constexpr uint32_t kControllerType = 16;
    constexpr uint8_t kTypeTracking = 20;
    constexpr uint32_t kControllerLead = 116;
    constexpr uint32_t kSubjectClock = 1184;
    constexpr uint32_t kSubjectX = 1136, kSubjectZ = 1144;
    constexpr uint32_t kContextWorld = 4;
    constexpr float kCoincident = 0x1.ad7f28p-24f;
    constexpr float kScale = 0x1.666666p+0f;   // game value 1.39999998
    constexpr float kOffset = 0x1.333332p-1f;  // game value 0.599999964

    GuestFrame frame(24);  // saved registers, fr15, the return address and the two output floats
    const uint32_t subject = load<uint32_t>(pair + kPairSubject);
    const uint32_t controller = load<uint32_t>(load<uint32_t>(pair + kPairController) + kControllerTeam);
    if (load<uint8_t>(controller + kControllerType) != kTypeTracking) return 0;

    const float lead = load<float>(controller + kControllerLead) - load<float>(subject + kSubjectClock);
    if (1.0f > lead) return 0;
    call_game<void>(kTrackPos, load<uint32_t>(context.address + kContextWorld), op_ftrc(lead), frame[0], frame[4]);
    const float dx = load<float>(subject + kSubjectX) - load<float>(frame[0]);
    const float dz = load<float>(subject + kSubjectZ) - load<float>(frame[4]);
    const float squared = dx * dx + dz * dz;
    const float distance = kCoincident > squared ? 0.0f : std::sqrt(squared);
    const float ratio = distance / lead;
    const float limit = kScale / load<float>(controller + kControllerLead) + kOffset;
    return limit > ratio ? 1 : 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0A4804, ai_slot_action_code, game::player::slot_action_code)
VS2_GAME_FUNCTION(0x0C0A3A10, ai_near_track_point, game::player::near_track_point)
