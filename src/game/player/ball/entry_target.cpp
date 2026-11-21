// Per-frame update of the target point of a ball AI record's current entry. The entry names a player (its byte +39);
// depending on the entry's ball action code and the animations involved, the point is handed to the predicted-ball
// store, set to the ball object's position after replaying the player's animation on the probe, delegated to
// 0C0B539E, or pulled towards the named player in proportion to how far a quadratic of the action descriptor rates the
// ball's distance below the player's. Field meanings beyond that are not established.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/context.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBallDistance = 0x0C0B13A8;   // ball_dist_to_point(ai) -> float
constexpr uint32_t kStorePredicted = 0x0C0B0C74;  // ball_store_predicted_pos(ai, word, scale, x, z)
constexpr uint32_t kFindTableRow = 0x0C0A49DA;   // ai_find_table_row(player, 1, &second, &first)
constexpr uint32_t kProbeAdvance = 0x0C0DA91A;   // player_probe_advance(player, endFrame)
constexpr uint32_t kProbeAdvanceUnscaled = 0x0C0DA958;  // (player, anim, flags, heading, start, end, x, z)
constexpr uint32_t kContactAnim = 0x0C0B5226;    // ball_contact_anim_for_point(player, &mirror, x, z) -> anim id
constexpr uint32_t kDelegate = 0x0C0B539E;       // (ai, rating)

// Ball AI record.
constexpr uint32_t kEntryIndex = 132;     // u8: current 44-byte entry (entries start at the record)
constexpr uint32_t kEntrySize = 44;
constexpr uint32_t kAction = 136;         // word: pointer to the current action descriptor
constexpr uint32_t kPullScale = 212;      // float
constexpr uint32_t kBlockedA = 228, kBlockedB = 232;  // words: 1 = no update
constexpr uint32_t kWaitWord = 308;       // word: checked when the event state is 5

// Entry of the ball AI record.
constexpr uint32_t kEntryX = 0, kEntryZ = 4;  // floats: the target point
constexpr uint32_t kEntrySpeed = 8;       // float
constexpr uint32_t kEntryCode = 37;       // u8: the ball action code
constexpr uint32_t kEntryPlayer = 39;     // s8: index of the player the entry is about

// Action descriptors (0C135AE4 + offset) for which nothing is updated.
constexpr uint32_t kActionTable = 0x0C135AE4;
constexpr uint32_t kSkippedActionA = kActionTable + 6720, kSkippedActionB = kActionTable + 10944,
                   kSkippedActionC = kActionTable + 11136;
// Action descriptor floats: the quadratic a*t*t + b*t + c.
constexpr uint32_t kRatingA = 48, kRatingB = 52, kRatingC = 56;

// Player record, the AI record it points to and the animation descriptors.
constexpr uint32_t kFlags = 24;           // word
constexpr uint32_t kAnimId = 68;          // s16
constexpr uint32_t kPositionX = 1136, kPositionZ = 1144;
constexpr uint32_t kAiRecord = 3328;
constexpr uint32_t kAiDistance = 148;     // float
constexpr uint32_t kAiPredictWord = 244;  // word handed to the predicted-ball store
constexpr uint32_t kAiHeading = 680;      // word
constexpr uint32_t kAiFlag836 = 836;      // u8
constexpr uint32_t kAiAnim = 838;         // u16: an animation id
constexpr uint32_t kCtxObjectTable = 56;  // context word: animation descriptors by id
constexpr uint32_t kDescClass = 17;       // u8 in a descriptor
constexpr uint32_t kDescLength = 96;      // float in a descriptor
constexpr int32_t kBallObject = 25;       // MatchContext::player slot of the ball object

constexpr uint32_t kEventState = 10;      // byte of the event record (the context word +0x18)

uint32_t descriptor(ContextPointer context, uint32_t anim) {
    return load<uint32_t>(load<uint32_t>(context.address + kCtxObjectTable) + 4 * anim);
}

uint32_t anim_class(uint32_t desc) { return load<uint8_t>(desc + kDescClass); }

uint32_t s16_at(uint32_t address) { return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address))); }

float rating(uint32_t action, float t) {
    const float a = load<float>(action + kRatingA), b = load<float>(action + kRatingB);
    return t * (a * t) + b * t + load<float>(action + kRatingC);
}

}  // namespace

void ball_entry_target_update(uint32_t ai, uint32_t other, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 48;  // six registers, pr, MACL and four local words
    constexpr uint32_t kLocalRow = 0, kLocalRowSecond = 4, kLocalWord = 8, kLocalMirror = 12;
    const float kCode13Scale = float_from_bits(0x3EB851EB);  // 0.36, one ulp below 0.36f
    const float kCode12Scale = float_from_bits(0x3F999999);  // 1.2, one ulp below 1.2f
    const float kEpsilon = float_from_bits(0x33D6BF94);      // 1e-7
    const float kMinPull = float_from_bits(0x3DCCCCCC);      // 0.1, one ulp below 0.1f
    const float kPullFactor = float_from_bits(0x3E056041);   // 0.13025, one ulp below 0.13025f
    constexpr float kNearRating = 20.0f;

    // The original saves MACL around its own multiply (whose product its callees see) and its calls.
    const SavedMacl savedMacl;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    const uint32_t entry = ai + multiply_u16(kEntrySize, load<uint8_t>(ai + kEntryIndex));
    const auto code = [entry]() { return load<uint8_t>(entry + kEntryCode); };

    if (game_mod(load<int8_t>(entry + kEntryPlayer), 11) == 0) return;
    if (load<uint32_t>(ai + kAction) == kSkippedActionA) return;
    if (load<uint32_t>(ai + kBlockedA) == 1) return;
    if (load<uint32_t>(ai + kBlockedB) == 1) return;
    if (code() == 11) return;
    const uint8_t eventState = load<uint8_t>(context_word(context, kCtxControlRecord) + kEventState);
    if (eventState == 5 && load<uint32_t>(ai + kWaitWord) == 0) return;

    const uint32_t player = ctx.player(load<int8_t>(entry + kEntryPlayer));
    const uint32_t ball = ctx.player(kBallObject);
    const uint32_t playerAi = load<uint32_t>(player + kAiRecord);
    store<uint32_t>(frame[kLocalWord], descriptor(context, load<uint16_t>(playerAi + kAiAnim)));
    const uint32_t playerAnim = descriptor(context, s16_at(player + kAnimId));
    if (anim_class(descriptor(context, s16_at(other + kAnimId))) == 30) return;
    const uint32_t action = load<uint32_t>(ai + kAction);
    if (action == kSkippedActionB || action == kSkippedActionC) return;

    if (code() == 13) {
        const float scale = load<float>(entry + kEntrySpeed) * kCode13Scale;
        call_game<void>(kStorePredicted, ai, load<uint32_t>(playerAi + kAiPredictWord), scale,
                        load<float>(player + kPositionX), load<float>(player + kPositionZ));
        return;
    }

    const float ballDistance = call_game<float>(kBallDistance, ai);
    const uint32_t currentAction = load<uint32_t>(ai + kAction);
    const float ballRating = rating(currentAction, ballDistance);
    const float playerRating = rating(currentAction, load<float>(playerAi + kAiDistance));
    // Replays the player's animation on the probe up to the frame of his table row.
    const auto advance_probe = [&]() {
        call_game<void>(kFindTableRow, player, 1u, frame[kLocalRowSecond], frame[kLocalRow]);
        call_game<void>(kProbeAdvance, player, static_cast<float>(load<int32_t>(frame[kLocalRow])));
    };
    const auto take_ball_position = [&]() {
        store<float>(entry + kEntryX, load<float>(ball + kPositionX));
        store<float>(entry + kEntryZ, load<float>(ball + kPositionZ));
    };

    if (code() == 12) {
        store<uint32_t>(frame[kLocalWord], load<uint32_t>(playerAi + kAiHeading));
        advance_probe();
        call_game<void>(kStorePredicted, ai, load<uint32_t>(frame[kLocalWord]), kCode12Scale,
                        load<float>(ball + kPositionX), load<float>(ball + kPositionZ));
        return;
    }

    const bool closeHold = anim_class(playerAnim) == 23 ||
                           (kNearRating > ballRating && load<uint8_t>(playerAi + kAiFlag836) == 1 &&
                            anim_class(load<uint32_t>(frame[kLocalWord])) == 1);
    if (closeHold) {
        advance_probe();
        take_ball_position();
        return;
    }

    const uint32_t playerClass = anim_class(playerAnim);
    if (playerClass == 3 || playerClass == 14) {
        store<uint32_t>(frame[kLocalWord], load<uint32_t>(playerAi + kAiHeading));
        advance_probe();
        const uint32_t anim = call_game<uint32_t>(kContactAnim, player, frame[kLocalMirror],
                                                  load<float>(ball + kPositionX), load<float>(ball + kPositionZ));
        const int32_t length = op_ftrc(load<float>(descriptor(context, anim & 0xFFFF) + kDescLength));
        store<int32_t>(frame[kLocalRow], length);
        call_game<void>(kProbeAdvanceUnscaled, player, anim & 0xFFFF, load<uint32_t>(player + kFlags),
                        load<uint32_t>(frame[kLocalWord]) & 0xFFFF, 1.0f, static_cast<float>(length),
                        load<float>(ball + kPositionX), load<float>(ball + kPositionZ));
        take_ball_position();
        return;
    }

    const uint32_t codeNow = code();
    const uint32_t classNow = anim_class(playerAnim);
    if ((codeNow == 0 || codeNow == 10) && (classNow == 2 || classNow == 13)) {
        call_game<void>(kDelegate, ai, ballRating);
        return;
    }

    // The ball is rated better than the player: pull the target towards the player.
    if (!(playerRating > ballRating)) return;
    const float shortfall = playerRating - ballRating;
    const float dx = load<float>(player + kPositionX) - load<float>(entry + kEntryX);
    const float dz = load<float>(player + kPositionZ) - load<float>(entry + kEntryZ);
    const float sumSquares = dx * dx + dz * dz;
    const float distance = kEpsilon > sumSquares ? 0.0f : std::sqrt(sumSquares);
    if (!(distance > kMinPull)) return;
    // The original scales by the reciprocal square root of the distance (not of its square).
    const float inverse = kEpsilon > distance ? 0.0f : 1.0f / std::sqrt(distance);
    const float pull = inverse * shortfall * load<float>(ai + kPullScale) * kPullFactor;
    const float targetX = load<float>(entry + kEntryX);
    store<float>(entry + kEntryX, pull * (load<float>(player + kPositionX) - targetX) + targetX);
    const float targetZ = load<float>(entry + kEntryZ);
    store<float>(entry + kEntryZ, pull * (load<float>(player + kPositionZ) - targetZ) + targetZ);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B4EC0, ball_entry_target_update, game::player::ball_entry_target_update)
