// The delegated target update of a ball AI record's current entry (from ball_entry_target_update): the entry names a
// player whose animation is replayed on the probe up to the time the entry is reached, then advanced through up to
// two more animations, and the probe's reference object position becomes the entry's target point. For the
// "predicted" action descriptor 0C1375E4 the predicted-ball store gets the point instead. Frame windows come from the
// per-class rows of the table 0C138910 (five signed bytes per row, -1 ends a row). What the windows mean for the
// animations is not established beyond what the code shows.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kEntryTime = 0x0C068698;        // ai_entry_time_float(key, player) -> float
constexpr uint32_t kStepsUntilEntry = 0x0C0686AE;  // ai_steps_until_entry(key, player) -> int
constexpr uint32_t kProbeAdvance = 0x0C0DA91A;     // player_probe_advance(player, endFrame)
constexpr uint32_t kProbeAdvanceUnscaled = 0x0C0DA958;  // (player, anim, flags, heading, start, end, x, z)
constexpr uint32_t kStorePredicted = 0x0C0B0C74;   // ball_store_predicted_pos(record, heading, scale, x, z)
constexpr uint32_t kActionClass = 0x0C0B4344;      // player_action_class(anim) -> 0..3
constexpr uint32_t kContactAnim = 0x0C0B5226;      // ball_contact_anim_for_point(player, &mirror, x, z) -> anim id

// Saved r8..r13, fr13..fr15, pr and MACL, plus 36 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 3 * 4 + 4 + 4 + 36;
constexpr uint32_t kMirrorOut = 20;   // ball_contact_anim_for_point's mirror word

// The match context (r14).
constexpr uint32_t kCtxObjects = 56;   // word: the animation objects, indexed by animation id
constexpr uint32_t kCtxPlayers = 196;
constexpr uint32_t kCtxProbeReference = 296;  // word: the object whose position the probe moves (players[25])

// The ball AI record and its entry.
constexpr uint32_t kRecordEntries = 0, kEntrySize = 44;
constexpr uint32_t kRecordEntryIndex = 132;  // u8
constexpr uint32_t kRecordAction = 136;      // word: the current action descriptor
constexpr uint32_t kEntryX = 0, kEntryZ = 4;
constexpr uint32_t kEntryPlayer = 39;        // s8
constexpr uint32_t kActionPredicted = 0x0C1375E4;

// The entry's player and its AI record.
constexpr uint32_t kPlayerFlags = 24;        // word: bit 1 mirrors the animation
constexpr uint32_t kPlayerHeading = 44;      // word
constexpr uint32_t kPlayerAnim = 68;         // u16: current animation id
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAnimStart = 1184;  // float
constexpr uint32_t kPlayerAnimFrame = 1188;  // float: the probe's frame
constexpr uint32_t kPlayerAnimLength = 1192; // float
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiKey = 628;             // the entry key the time functions take (an address inside the AI)
constexpr uint32_t kAiHeading = 680;         // word
constexpr uint32_t kAiTurnPerStep = 804;     // word
constexpr uint32_t kAiChainMode = 836;       // u8: 1 chains the AI's next animation, 0 the current one
constexpr uint32_t kAiNextAnim = 838;        // u16
constexpr uint32_t kAiNextStart = 840;       // float
constexpr uint32_t kAiNextMirror = 849;      // u8
constexpr uint32_t kObjectKind = 17;         // u8 of an animation object
constexpr uint32_t kObjectTurn = 84;         // word: heading change of the animation
constexpr uint32_t kObjectLength = 96;       // float

constexpr uint32_t kClassTable = 0x0C138910, kClassRowSize = 5, kClassColumns = 5;
constexpr int8_t kRowEnd = -1;
constexpr uint8_t kKindWindowed = 2, kKindFixed = 23;
constexpr uint32_t kMirrorBit = 0x2;
constexpr float kPredictedScale = 0x1.0ac082p-3f;  // 0.13025 (0x3E056041)

uint32_t context_word(ContextPointer context, uint32_t offset) { return load<uint32_t>(context.address + offset); }

uint32_t animation_object(ContextPointer context, uint32_t anim) {
    return load<uint32_t>(context_word(context, kCtxObjects) + 4 * anim);
}

// One byte of the class table, in the row of the animation's action class (looked up afresh each time, as the
// original calls player_action_class for every read).
int8_t class_value(uint32_t anim, uint32_t column) {
    const uint32_t row = kClassTable + kClassRowSize * call_game<uint32_t>(kActionClass, anim);
    return load<int8_t>(row + column);
}

// Advances `anim` on the probe from `start` to `end`, moving the reference object (read once on entry, as the
// original keeps it in a register).
void advance_unscaled(uint32_t reference, uint32_t player, uint32_t anim, uint32_t flags, uint32_t heading, float start,
                      float end) {
    call_game<void>(kProbeAdvanceUnscaled, player, anim, flags, heading, start, end, load<float>(reference + kPlayerX),
                    load<float>(reference + kPlayerZ));
}

}  // namespace

// ball_entry_target_delegate @0C0B539E (record, rating).
void entry_target_delegate(uint32_t record, float rating, ContextPointer context) {
    // The original saves MACL around its entry multiply and the step product.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const uint32_t entry =
        record + kRecordEntries + multiply_u16(kEntrySize, load<uint8_t>(record + kRecordEntryIndex));
    const uint32_t player = load<uint32_t>(context.address + kCtxPlayers + 4 * load<int8_t>(entry + kEntryPlayer));
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint16_t nextAnim = load<uint16_t>(ai + kAiNextAnim);
    const uint32_t nextObject = animation_object(context, nextAnim);
    const uint16_t currentAnim = load<uint16_t>(player + kPlayerAnim);
    const uint32_t currentObject = animation_object(context, currentAnim);
    const uint32_t reference = context_word(context, kCtxProbeReference);
    uint32_t heading = load<uint32_t>(ai + kAiHeading);
    const uint8_t nextMirror = load<uint8_t>(ai + kAiNextMirror);
    const uint8_t currentMirror = (load<uint32_t>(player + kPlayerFlags) >> 1) & 1;

    // The descriptor is tested before the probe runs, as in the original.
    const bool predicted = load<uint32_t>(record + kRecordAction) == kActionPredicted;
    const float time = call_game<float>(kEntryTime, ai + kAiKey, player);
    call_game<void>(kProbeAdvance, player, time);
    if (predicted) {
        call_game<void>(kStorePredicted, record, heading, rating * kPredictedScale, load<float>(reference + kPlayerX),
                        load<float>(reference + kPlayerZ));
        return;
    }

    // Unless the probe already stands at the entry time, the heading is the player's plus the current animation's
    // turn (mirrored) plus the AI's turn per step for the steps still to go.
    if (time != load<float>(player + kPlayerAnimFrame)) {
        int32_t turn = static_cast<int32_t>(load<uint32_t>(currentObject + kObjectTurn));
        if (currentMirror != 0) turn = -turn;
        heading = static_cast<uint32_t>(turn) + load<uint32_t>(player + kPlayerHeading);
        const uint32_t steps = call_game<uint32_t>(kStepsUntilEntry, ai + kAiKey, player);
        heading += multiply_32(steps, load<uint32_t>(ai + kAiTurnPerStep));
    }
    heading &= 0xFFFF;

    float start = 0.0f, end = 0.0f;
    const uint8_t chainMode = load<uint8_t>(ai + kAiChainMode);
    if (chainMode == 1 && load<uint8_t>(nextObject + kObjectKind) == kKindWindowed) {
        // Chain the AI's next animation from its start frame to the first window bound beyond it.
        start = load<float>(ai + kAiNextStart);
        for (uint32_t column = 0; column < kClassColumns; ++column) {
            const int8_t bound = class_value(nextAnim, column);
            if (bound == kRowEnd) break;
            if (bound > static_cast<int32_t>(op_ftrc(start))) {
                end = static_cast<float>(class_value(nextAnim, column));
                break;
            }
        }
        advance_unscaled(reference, player, nextAnim, load<uint32_t>(player + kPlayerFlags), heading, start, end);
    } else if (chainMode == 0 && load<uint8_t>(currentObject + kObjectKind) == kKindWindowed) {
        // The current animation, when the entry time falls within its frames: from the window starting at the
        // entry time to the next bound (or the row's first window when it is the last).
        const auto frames = [&] {
            return load<float>(player + kPlayerAnimStart) + load<float>(player + kPlayerAnimLength);
        };
        const float whole = static_cast<float>(static_cast<int32_t>(op_ftrc(frames() + 1.0f)));
        const float fraction = (frames() - whole) + 1.0f;
        const int32_t last = fraction == 0.0f ? static_cast<int32_t>(op_ftrc(frames() + 1.0f))
                                              : static_cast<int32_t>(op_ftrc(frames() + 1.0f)) + 1;
        if (!(time > static_cast<float>(last))) {
            for (uint32_t column = 0; column < kClassColumns; ++column) {
                const int8_t bound = class_value(currentAnim, column);
                if (bound == kRowEnd) break;
                if (bound != static_cast<int32_t>(op_ftrc(time))) continue;
                if (class_value(currentAnim, column + 1) == kRowEnd) {
                    start = static_cast<float>(class_value(currentAnim, 0));
                    end = static_cast<float>(class_value(currentAnim, 1));
                } else {
                    start = static_cast<float>(bound);
                    end = static_cast<float>(class_value(currentAnim, column + 1));
                }
                break;
            }
            advance_unscaled(reference, player, currentAnim, load<uint32_t>(player + kPlayerFlags), heading, start,
                             end);
        }
    }

    // Then the contact animation (or the AI's next one of the fixed kind) over its whole length, mirrored as its
    // flag says, and the reference position becomes the entry's target.
    uint32_t anim;
    uint8_t mirror;
    if (load<uint8_t>(ai + kAiChainMode) == 1 && load<uint8_t>(nextObject + kObjectKind) == kKindFixed) {
        anim = nextAnim;
        mirror = nextMirror;
    } else {
        anim = call_game<uint32_t>(kContactAnim, player, frame[kMirrorOut], load<float>(reference + kPlayerX),
                                   load<float>(reference + kPlayerZ));
        mirror = static_cast<uint8_t>(currentMirror ^ load<uint32_t>(frame[kMirrorOut]));
    }
    const uint32_t flags = mirror == 1 ? (load<uint32_t>(player + kPlayerFlags) | kMirrorBit)
                                       : (load<uint32_t>(player + kPlayerFlags) & ~kMirrorBit);
    const uint32_t object = animation_object(context, anim & 0xFFFF);
    advance_unscaled(reference, player, anim & 0xFFFF, flags, heading, 1.0f, load<float>(object + kObjectLength));
    store<uint32_t>(entry + kEntryX, load<uint32_t>(reference + kPlayerX));
    store<uint32_t>(entry + kEntryZ, load<uint32_t>(reference + kPlayerZ));
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B539E, ball_entry_target_delegate, game::player::entry_target_delegate)
