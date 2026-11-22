// The third action decider of ai_try_actions: an action of kind 4 (the AI record's byte +197), allowed when the
// team record's byte +24 is 4. Its sub-kind (+199) and a direction are chosen from the candidate rating, or else
// from up to three target searches: a rated candidate gives sub-kind 23 and a turn of 0, 45 or 90 degrees toward the
// player's x side; a target found by search 1 or 2 gives sub-kind 126 and a turn by how far the target lies off the
// record's heading (+52); search 3 picks an option from the table at 0C12BCB4 (sub-kind and turn). The map cell in
// that direction (from the descriptor's heading offset) feeds the action pipeline, and the resolved action is
// applied when its object has kind 15 or 16. Returns 1 when applied, else 0.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/action_word.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kCompareXSide = 0x0C064578;    // ai_compare_x_side(record, player): -1 or 1
constexpr uint32_t kCandidateRating = 0x0C06465C; // ai_candidate_rating(record, player): 0, 1 or 2
constexpr uint32_t kSelectTarget = 0x0C0641AE;    // ai_kind4_target_search(record, player, pass, out heading): 1 when found
constexpr uint32_t kBestOption = 0x0C06492C;      // ai_kind4_best_option_index(player): index into kOptions
constexpr uint32_t kMapCell = 0x0C0E16AA;         // map_cell_lookup_value(angle)
constexpr uint32_t kDispatchKind = 0x0C0ED614;    // anim_key_dispatch(record, player, descriptor, mode) + kind pointer
constexpr uint32_t kResolveAction = 0x0C0616AE;   // ai_pipeline_resolve_action_word(record, player, action, value) + three pushed words
constexpr uint32_t kApplyAction = 0x0C061078;     // ai_pipeline_apply_action(record, player, value, action) + four pushed words

constexpr uint32_t kOptions = 0x0C12BCB4;         // 4-byte options: sub-kind byte, then a u16 turn at +2

constexpr uint32_t kContextObjects = 56;          // word of the match context: table of object pointers
constexpr uint32_t kObjectKind = 17;              // byte

constexpr uint32_t kRecordDescriptor = 0;         // word: current descriptor
constexpr uint32_t kRecordHeading = 52;           // word
constexpr uint32_t kRecordKind = 197;             // byte: action kind
constexpr uint32_t kRecordSubKind = 199;          // byte: action sub-kind
constexpr uint32_t kDescriptorTurn = 84;          // word: heading offset
constexpr uint32_t kPlayerFlags = 24;             // word: bit 1 mirrors the descriptor's turn
constexpr uint32_t kPlayerTeam = 0xD00;           // word: team record
constexpr uint32_t kTeamMode = 24;                // byte: 4 allows this action

constexpr uint8_t kKind = 4;
constexpr uint8_t kSubKindRated = 23, kSubKindFound = 126;
constexpr uint8_t kObjectKindA = 16, kObjectKindB = 15;
constexpr float kDegree = 0x1.6C16C0p+7f;         // game value 182.044434: binary angle units per degree
constexpr uint32_t kSmallTurn = 45, kLargeTurn = 90;  // degrees
constexpr uint32_t kGapStraight = 2047, kGapSmall = 6143, kGapLarge = 10239;

uint32_t byte_word(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address))); }

}  // namespace

// ai_attempt_kind4_action
int32_t attempt_kind4_action(uint32_t record, uint32_t player, ContextPointer context) {
    // Locals of the original's frame.
    constexpr uint32_t kSide = 0;          // byte: the player's x side, -1 or 1
    constexpr uint32_t kFound = 4;         // word: heading found by a target search
    constexpr uint32_t kKindCopy = 8;      // byte: the record's kind on entry, handed to the animation dispatch
    constexpr uint32_t kSubKindCopy = 12;  // byte: the record's sub-kind on entry, restored on failure
    constexpr uint32_t kTeam = 16;         // word
    constexpr uint32_t kCell = 20;         // byte: map cell value in the chosen direction
    constexpr uint32_t kCellHigh = 21;     // byte: 0
    constexpr uint32_t kAction = 24;       // the resolved action word
    const SavedMacl savedMacl;
    GuestFrame frame(64);  // six saved registers, a saved float, return address, MACL and 28 bytes of locals

    store<uint32_t>(frame[kTeam], load<uint32_t>(player + kPlayerTeam));
    store<uint8_t>(frame[kKindCopy], load<uint8_t>(record + kRecordKind));
    store<uint8_t>(frame[kSubKindCopy], load<uint8_t>(record + kRecordSubKind));
    store<uint8_t>(frame[kSide], static_cast<uint8_t>(call_game<uint32_t>(kCompareXSide, record, player)));
    store<uint8_t>(frame[kCell], 1);
    store<uint8_t>(frame[kCellHigh], 0);
    if (load<uint8_t>(load<uint32_t>(frame[kTeam]) + kTeamMode) != kKind) {
        if (load<uint8_t>(record + kRecordKind) == kKind) store<uint8_t>(record + kRecordKind, 0);
        return 0;
    }
    store<uint8_t>(record + kRecordKind, kKind);

    const uint8_t rating = call_game<uint8_t>(kCandidateRating, record, player);
    int32_t direction = load<int32_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorTurn);
    if (((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0) direction = -direction;

    // A turn of `degrees` toward the player's x side, in binary angle units (the product goes through MACL).
    const auto side_turn = [&](uint32_t degrees) {
        const int32_t signedDegrees = multiply_s16(degrees, byte_word(frame[kSide]));
        return static_cast<int32_t>(op_ftrc(static_cast<float>(signedDegrees) * kDegree));
    };
    const auto look_up_cell = [&](int32_t turn) {
        direction = static_cast<int16_t>(direction + turn);
        store<uint8_t>(frame[kCell], call_game<uint8_t>(kMapCell, static_cast<uint32_t>(direction)));
    };

    if (rating != 0) {
        store<uint8_t>(record + kRecordSubKind, kSubKindRated);
        int32_t turn = 0;
        if (rating == 1) turn = side_turn(kSmallTurn);
        else if (rating == 2) turn = side_turn(kLargeTurn);
        look_up_cell(turn);
    } else {
        bool chosen = false;
        for (uint32_t pass = 1; pass <= 2 && !chosen; ++pass) {
            if (call_game<int32_t>(kSelectTarget, record, player, pass, frame[kFound]) != 1) continue;
            store<uint8_t>(record + kRecordSubKind, kSubKindFound);
            const uint32_t found = load<uint32_t>(frame[kFound]);
            const int32_t gap = static_cast<int16_t>(found - load<uint32_t>(record + kRecordHeading));
            const uint32_t gapSize = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
            int32_t turn = 0;
            chosen = true;
            if (gapSize > kGapLarge) {
                chosen = false;  // too far off: the cell is still looked up, then the next search runs
            } else if (gapSize > kGapSmall) {
                turn = side_turn(kLargeTurn);
            } else if (gapSize > kGapStraight) {
                turn = side_turn(kSmallTurn);
            }
            look_up_cell(turn);
        }
        if (!chosen) {
            if (call_game<int32_t>(kSelectTarget, record, player, 3u, frame[kFound]) != 1) {
                store<uint8_t>(record + kRecordKind, 0);
                store<uint8_t>(record + kRecordSubKind, load<uint8_t>(frame[kSubKindCopy]));
                return 0;
            }
            const uint32_t option = kOptions + 4 * static_cast<uint32_t>(call_game<uint8_t>(kBestOption, player));
            store<uint8_t>(record + kRecordSubKind, load<uint8_t>(option));
            const int32_t turned = static_cast<int16_t>(direction + load<uint16_t>(option + 2));
            store<uint8_t>(frame[kCell], call_game<uint8_t>(kMapCell, static_cast<uint32_t>(turned)));
        }
    }

    uint32_t value;
    {
        const PushedWords kindPointer{frame[kKindCopy]};  // stays pushed for the next call
        value = call_game<uint32_t>(kDispatchKind, record, player, load<uint32_t>(record + kRecordDescriptor), 0u);
        const PushedWords resolveArgs{byte_word(record + kRecordKind), 0u, frame[kCell]};
        call_game<void>(kResolveAction, record, player, frame[kAction], value);
    }
    const uint32_t objects = load<uint32_t>(context.address + kContextObjects);
    const uint32_t object = load<uint32_t>(objects + 4 * action_index(frame[kAction]));
    const uint8_t objectKind = load<uint8_t>(object + kObjectKind);
    if (objectKind != kObjectKindA && objectKind != kObjectKindB) return 0;
    const PushedWords applyArgs{0u, 1u, byte_word(frame[kCellHigh]), byte_word(frame[kCell])};
    call_game<void>(kApplyAction, record, player, value, frame[kAction]);
    return 1;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C063F04, ai_attempt_kind4_action, game::player::attempt_kind4_action)
