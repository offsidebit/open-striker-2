// The turn of a formation step (ai_formation_step, run by ai_start_formation_step in checks.cpp): for the AI slot
// record's action entry it decides how far the player still has to turn (+172, a signed 16-bit angle) and spreads
// that turn, and the heading change of the entry's own offset (+16), over the frames left in the entry
// (ratio_round_up of the entry's remaining length by the caller's step length). The target heading depends on the
// slot's code byte +138: the ball's heading (codes 4, 5, 11, 12, 25, 57, 59), the direction of the kick record's
// point (27, 28, 50, 54, 61, 62, clamped by the animation's turn limits), the AI record's stored points and
// headings, or none (the three words are cleared).
//
// Each "per frame" value is the 16-bit magnitude of an angle, with its sign, divided by the frame count and
// truncated, as the original computes it.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "sh4ctx.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kTestFlags18 = 0x0C0E4C66;     // player_test_flags_0x18(player)
constexpr uint32_t kRatioRoundUp = 0x0C109E6A;    // ratio_round_up(a, b): a / b in whole frames, rounded up
constexpr uint32_t kClampTurn = 0x0C0F8110;       // player_clamp_turn(player, angle, low, high) + side word
constexpr uint32_t kTurnLimits = 0x0C0F7E9A;      // player_turn_limits(player, entry, low out, high out) + 2 words
constexpr uint32_t kAngleCheck = 0x0C0F85BC;      // player_heading_within_goal_posts(player, angle, out, count)

// Match context (r14).
constexpr uint32_t kContextAngle = 0;             // the angle routine: (x, z) -> binary angle
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextKick = 16;             // kick record: target point +32/+36, float +68, byte +88
constexpr uint32_t kContextBall = 20;             // ball record: half-word +148 is its heading
constexpr uint32_t kContextPhaseCode = 28;        // record whose byte +204 is a phase code
constexpr uint32_t kContextTeams = 76;
constexpr uint32_t kContextControllers = 84;
constexpr uint32_t kContextPlayers = 196;
constexpr uint32_t kKickX = 32, kKickZ = 36, kKickValue = 68, kKickKind = 88;
constexpr uint32_t kBallHeading = 148;
constexpr uint32_t kPhaseCodeByte = 204;
constexpr uint32_t kMatchReceiver = 176;          // word: a player number
constexpr uint32_t kTeamWord120 = 120;
constexpr uint32_t kControllerRecord = 4, kControllerFlag18 = 18, kControllerBusy = 56;
constexpr uint32_t kControlledHeadingA = 244, kControlledHeadingB = 540;   // of the controller's record

// Action entry.
constexpr uint32_t kEntryId = 0;
constexpr uint32_t kEntryLean = 40;               // float
constexpr uint32_t kEntryOffset = 84;             // word: heading offset of the entry
constexpr uint32_t kEntryEnd = 96;                // float: length at which codes 71..81 end
constexpr uint32_t kEntryKind = 100;              // word: 2 has no turn for codes 4.. and 61, 62
constexpr uint32_t kEntryStart = 120, kEntryLength = 124;   // floats
constexpr uint32_t kEntryHeadingOffset = 136;     // word

// Slot record.
constexpr uint32_t kSlotEntry = 0;
constexpr uint32_t kSlotStep = 16;                // word: heading change per frame
constexpr uint32_t kSlotFixedTurn = 41;           // signed byte: 1 takes the AI record's turn
constexpr uint32_t kSlotTurnSource = 64;          // word
constexpr uint32_t kSlotByte82 = 82;
constexpr uint32_t kSlotByte137 = 137;            // signed byte
constexpr uint32_t kSlotCode = 138;               // byte
constexpr uint32_t kSlotAnimation = 140;          // half-word
constexpr uint32_t kSlotTurn = 172;               // word: signed turn still to do
constexpr uint32_t kSlotTurnRate = 176;           // word: turn per frame
constexpr uint32_t kSlotCandidateValid = 208;     // byte

// Player and AI records.
constexpr uint32_t kPlayerNumber = 12;            // signed byte
constexpr uint32_t kPlayerTeamSlot = 14;          // signed byte
constexpr uint32_t kPlayerFlags = 24;             // word: bit 1 mirrors the player, bit 8 repeats an animation
constexpr uint32_t kPlayerHeading = 44;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerDistance = 1184;        // float: distance covered along the entry
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiTurn = 84;                  // word
constexpr uint32_t kAiHeading = 96;               // half-word
constexpr uint32_t kAiHold = 103;                 // signed byte: 1 has no turn
constexpr uint32_t kAiHeading204 = 204;           // half-word
constexpr uint32_t kAiPoint = 480;                // word: non-zero aims at the point +512/+516
constexpr uint32_t kAiPointX = 512, kAiPointZ = 516;
constexpr uint32_t kAiMark = 500;                 // word: a player number
constexpr uint32_t kAiTargetX = 524, kAiTargetZ = 528;
constexpr uint32_t kAiHeading540 = 540;           // half-word

constexpr uint32_t kHalfTurnLimit = 8191, kTurnLimitNarrow = 1820, kTurnLimitMedium = 2730, kTurnLimitWide = 4095;
constexpr int32_t kSideShift = 5461;              // binary angle of the side step for animations 405..412
constexpr uint32_t kQuarterTurn = 16383, kThreeQuarterTurn = 49153;
constexpr float kRepeatScale = 0.75f;             // animation 549 turns over three quarters of the frames

// An angle reduced to 16 bits of magnitude, keeping its sign.
int32_t signed_magnitude(uint32_t angle) {
    return static_cast<int32_t>(angle) >= 0 ? static_cast<int32_t>(angle & 0xFFFF)
                                            : -static_cast<int32_t>((0u - angle) & 0xFFFF);
}

uint32_t per_frame(uint32_t angle, float frames) {
    return op_ftrc(static_cast<float>(signed_magnitude(angle)) / frames);
}

uint32_t angle16(uint32_t value) { return static_cast<uint16_t>(value); }
uint32_t signed16(uint32_t value) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(value))); }

}  // namespace

// ai_formation_step: see the file comment. `animation` is the player's animation (his half-word +68), `mirror`
// whether the entry's offset turns the other way, `stepLength` the player's length per frame.
void formation_step(uint32_t slot, uint32_t player, uint32_t animationArgument, uint32_t mirror, float stepLength,
                    ContextPointer context) {
    // r8-r13, fr14, fr15, pr and 44 bytes of locals (the turn limits at +32/+36, a checked angle at +28).
    GuestFrame frame(80);
    const uint32_t ctx = context.address;
    const auto context_word = [&](uint32_t offset) { return load<uint32_t>(ctx + offset); };
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const auto entry = [&]() { return load<uint32_t>(slot + kSlotEntry); };
    const auto heading = [&]() { return load<uint32_t>(player + kPlayerHeading); };
    const auto flag_bit = [&](uint32_t bit) { return (load<uint32_t>(player + kPlayerFlags) >> bit) & 1; };

    uint32_t offset = load<uint32_t>(entry() + kEntryOffset);
    if ((mirror & 0xFF) != 0) offset = 0u - offset;

    const auto clear = [&]() {
        store<uint32_t>(slot + kSlotStep, 0);
        store<uint32_t>(slot + kSlotTurnRate, 0);
        store<uint32_t>(slot + kSlotTurn, 0);
    };
    const auto turn = [&]() { return load<uint32_t>(slot + kSlotTurn); };
    const auto set_turn = [&](uint32_t value) { store<uint32_t>(slot + kSlotTurn, value); };
    const auto spread_turn = [&](float frames) { store<uint32_t>(slot + kSlotTurnRate, per_frame(turn(), frames)); };
    const auto set_step = [&](uint32_t angle, float frames) {
        store<uint32_t>(slot + kSlotStep, per_frame(angle, frames));
    };
    // The AI record's heading relative to the player's.
    const auto ai_heading_gap = [&]() {
        return signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading)) - heading());
    };
    const auto direction_to = [&](float x, float z) {
        const float dx = x - load<float>(player + kPlayerX);
        const float dz = z - load<float>(player + kPlayerZ);
        return angle16(call_game<int32_t>(context_word(kContextAngle), context, dx, dz));
    };
    // The entry's own heading offset on the player's heading, mirrored for a mirrored player.
    const auto entry_heading = [&]() {
        const uint32_t entryOffset = load<uint32_t>(entry() + kEntryHeadingOffset);
        return angle16(heading() + (flag_bit(1) != 0 ? 0u - entryOffset : entryOffset));
    };
    const auto blocked = [&]() {
        return load<int8_t>(ai + kAiHold) == 1 ||
               (load<uint8_t>(slot + kSlotByte82) == 2 && load<uint8_t>(slot + kSlotCandidateValid) == 1);
    };

    if (call_game<int32_t>(kTestFlags18, player) == 0 || flag_bit(8) != 1) {
        if (!(load<float>(entry() + kEntryLength) > load<float>(player + kPlayerDistance))) {
            clear();
            return;
        }
    }

    const uint32_t animation = animationArgument & 0xFFFF;

    // The same animation once more: the turn is spread over the whole entry.
    if (load<uint16_t>(slot + kSlotAnimation) == animation && flag_bit(8) == 1) {
        const float frames = static_cast<float>(call_game<int32_t>(
            kRatioRoundUp, load<float>(entry() + kEntryLength) - load<float>(entry() + kEntryStart), stepLength));
        g_cpu.fr.f[4] = frames;   // the original leaves the frame count in the first float argument register
        if (frames == 0.0f) {
            clear();
            return;
        }
        if (load<int8_t>(slot + kSlotFixedTurn) == 1) {
            set_turn(load<uint32_t>(ai + kAiTurn));
            spread_turn(frames);
            set_step(offset + ai_heading_gap(), frames);
            return;
        }
        if (blocked()) {
            clear();
            return;
        }
        if (animation == 549) {
            set_turn(signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading540)) - heading()));
            store<uint32_t>(slot + kSlotTurnRate,
                            op_ftrc(static_cast<float>(signed_magnitude(turn())) / (frames * kRepeatScale)));
        } else {
            set_turn(load<uint32_t>(ai + kAiTurn));
            spread_turn(frames);
        }
        set_step(offset, frames);
        return;
    }

    // The frames left from the player's distance (at least the entry's start) to the entry's length.
    const float covered = load<float>(player + kPlayerDistance);
    const float start = load<float>(entry() + kEntryStart);
    const float from = covered > start ? covered : start;
    const float frames =
        static_cast<float>(call_game<int32_t>(kRatioRoundUp, load<float>(entry() + kEntryLength) - from, stepLength));
    if (!(frames > 0.0f)) {
        clear();
        return;
    }

    // Turn towards the slot's source angle, the entry offset following the AI record's heading.
    const auto follow_ai_heading = [&]() {
        set_turn(load<uint32_t>(slot + kSlotTurnSource));
        spread_turn(frames);
        set_step(offset + ai_heading_gap(), frames);
    };
    const auto turn_and_step = [&]() {
        spread_turn(frames);
        set_step(offset + turn(), frames);
    };

    const uint32_t code = load<uint8_t>(slot + kSlotCode);
    switch (code) {
        case 4:
        case 5:
        case 11:
        case 12:
        case 25:
        case 57:
        case 59: {
            // Towards the ball's heading, half of the gap.
            if (load<int32_t>(entry() + kEntryKind) == 2) {
                clear();
                return;
            }
            const uint32_t base = (animation == 99 || animation == 97 || animation == 100 || animation == 98)
                                      ? angle16(heading())
                                      : entry_heading();
            const int32_t gap = static_cast<int16_t>(
                static_cast<uint32_t>(load<int16_t>(context_word(kContextBall) + kBallHeading)) - base);
            set_turn(static_cast<uint32_t>((gap + (gap < 0 ? 1 : 0)) >> 1));
            turn_and_step();
            return;
        }
        case 17:
        case 23: follow_ai_heading(); return;
        case 27:
        case 28:
        case 50:
        case 54: {
            // Towards the kick record's point, within limits chosen by the code and the kick's kind.
            const uint32_t kick = context_word(kContextKick);
            const uint32_t side = flag_bit(1);
            const uint32_t kickKind = load<uint8_t>(kick + kKickKind);
            const uint32_t base = entry_heading();
            const uint32_t direction = direction_to(load<float>(kick + kKickX), load<float>(kick + kKickZ));
            uint32_t low = kHalfTurnLimit, high = kTurnLimitNarrow;
            const uint32_t team =
                context_word(kContextTeams + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)));
            if (load<int32_t>(team + kTeamWord120) == 1 && load<uint8_t>(slot + kSlotCode) == 54) {
                set_turn(0);
            } else {
                set_turn(signed16(direction - base));
            }
            if (load<uint8_t>(slot + kSlotCode) == 50) {
                high = kTurnLimitWide;
            } else if (load<uint8_t>(slot + kSlotCode) == 54) {
                high = kHalfTurnLimit;
            } else if (kickKind == 1 || kickKind == 2 || kickKind == 3) {
                high = kTurnLimitMedium;
            }
            if (animation == 159 && load<float>(context_word(kContextKick) + kKickValue) == 0.0f) {
                low = kTurnLimitMedium;
                high = kTurnLimitNarrow;
            }
            {
                PushedWords pushed{side};
                set_turn(call_game<uint32_t>(kClampTurn, player, turn(), low, high));
            }
            turn_and_step();
            return;
        }
        case 61:
        case 62: {
            // Towards the kick record's point, within the animation's own turn limits.
            if (load<int32_t>(entry() + kEntryKind) == 2) {
                clear();
                return;
            }
            const uint32_t side = flag_bit(1);
            uint32_t base = entry_heading();
            const uint32_t kick = context_word(kContextKick);
            const uint32_t direction = direction_to(load<float>(kick + kKickX), load<float>(kick + kKickZ));
            {
                PushedWords pushed{0u, side};
                call_game(kTurnLimits, player, entry(), frame[32], frame[36]);
            }
            if (call_game<int32_t>(kAngleCheck, player, base, frame[28], 0u) == 0) base = load<uint32_t>(frame[28]);
            set_turn(signed16(direction - base));
            {
                PushedWords pushed{side};
                set_turn(call_game<uint32_t>(kClampTurn, player, turn(), load<uint32_t>(frame[32]),
                                             load<uint32_t>(frame[36])));
            }
            turn_and_step();
            return;
        }
        case 24:
            if (load<int32_t>(ai + kAiPoint) == 0) {
                if (load<int8_t>(slot + kSlotFixedTurn) == 1) {
                    follow_ai_heading();
                } else if (blocked()) {
                    clear();
                } else {
                    set_turn(load<uint32_t>(slot + kSlotTurnSource));
                    spread_turn(frames);
                    set_step(offset, frames);
                }
            } else {
                // Towards the AI record's point; the step is left as it is.
                const uint32_t direction = direction_to(load<float>(ai + kAiPointX), load<float>(ai + kAiPointZ));
                set_turn(signed16(direction - (heading() + offset)));
                spread_turn(frames);
            }
            return;
        case 65: {
            const int32_t id = load<int32_t>(entry() + kEntryId);
            if (id == 550) {
                const float covered550 = load<float>(player + kPlayerDistance);
                g_cpu.fr.f[4] = covered550;   // left in the first float argument register, as the original does
                if (load<float>(entry() + kEntryStart) > covered550) return;
                if (!(load<float>(entry() + kEntryLength) > covered550)) return;
                set_turn(signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading204)) - heading()));
                spread_turn(frames);
            } else if (id == 614 || id == 617 || id == 615 || id == 618 || id == 616) {
                const uint32_t direction = direction_to(load<float>(ai + kAiTargetX), load<float>(ai + kAiTargetZ));
                set_turn(signed16(direction - heading()));
                spread_turn(frames);
            }
            return;
        }
        case 14: {
            const int32_t id = load<int32_t>(entry() + kEntryId);
            if (id == 570 || id == 572 || id == 602 || id == 620) {
                const float x = load<float>(ai + kAiTargetX), z = load<float>(ai + kAiTargetZ);
                const uint32_t base = angle16(heading() + offset);
                set_turn(signed16(direction_to(x, z) - base));
                spread_turn(frames);
            } else {
                follow_ai_heading();
            }
            return;
        }
        case 80:
            if (load<int8_t>(slot + kSlotByte137) != 0) {
                clear();
                return;
            }
            [[fallthrough]];
        case 71:
        case 72:
        case 73:
        case 74:
        case 81: {
            // Over the frames left to the entry's end.
            const float endFrames = static_cast<float>(call_game<int32_t>(
                kRatioRoundUp, load<float>(entry() + kEntryEnd) - load<float>(player + kPlayerDistance), stepLength));
            g_cpu.fr.f[4] = endFrames;   // left in the first float argument register, as the original does
            if (endFrames == 0.0f) {
                clear();
                return;
            }
            set_turn(signed16(static_cast<uint32_t>(load<int16_t>(ai + kAiHeading204)) - (heading() + offset)));
            spread_turn(endFrames);
            set_step(offset + ai_heading_gap(), endFrames);
            return;
        }
        case 77:
        case 79: {
            // A quarter turn off the controlled player's heading, when his controller allows it.
            const uint32_t controller =
                context_word(kContextControllers + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerTeamSlot)));
            const uint32_t current = entry();
            bool aim = false;
            if (load<int32_t>(controller + kControllerBusy) == 0 &&
                std::fabs(load<float>(current + kEntryLean)) > 1.0f &&
                static_cast<int32_t>(load<uint8_t>(controller + kControllerFlag18)) > 0) {
                const int32_t entryOffset = load<int32_t>(current + kEntryOffset);
                const uint32_t size =
                    entryOffset >= 0 ? static_cast<uint32_t>(entryOffset) : 0u - static_cast<uint32_t>(entryOffset);
                aim = static_cast<int32_t>(size & 0xFFFF) < static_cast<int32_t>(kQuarterTurn);
            }
            if (aim) {
                const uint32_t controlled = load<uint32_t>(controller + kControllerRecord);
                const uint32_t headingB = load<uint32_t>(controlled + kControlledHeadingB);
                const int32_t gap = static_cast<int16_t>(
                    static_cast<uint32_t>(load<int16_t>(controlled + kControlledHeadingA)) - headingB);
                const uint32_t quarter = gap >= 0 ? kQuarterTurn : kThreeQuarterTurn;
                set_turn(signed16(angle16(headingB + quarter) - heading()));
            } else {
                set_turn(0);
            }
            spread_turn(frames);
            store<uint32_t>(slot + kSlotStep, 0);
            return;
        }
        case 15:
        case 16:
        case 1:
        case 26:
        case 29:
        case 30:
        case 35:
        case 36:
        case 37:
        case 38:
        case 39:
        case 40:
        case 41:
        case 42:
        case 43:
        case 44:
        case 45:
        case 46:
        case 47:
        case 48:
        case 49:
        case 51:
        case 52:
        case 53:
        case 63:
        case 64:
        case 82:
        case 83: clear(); return;
        default: break;
    }

    // The remaining codes.
    if (animation >= 405 && !(animation > 412)) {
        // Side steps: a fixed sixth of a half turn to the player's side.
        set_turn(load<uint32_t>(slot + kSlotTurnSource) +
                 static_cast<uint32_t>(flag_bit(1) != 0 ? kSideShift : -kSideShift));
        spread_turn(frames);
        set_step(offset, frames);
        return;
    }
    if (load<int8_t>(slot + kSlotFixedTurn) == 1) {
        follow_ai_heading();
        return;
    }
    if (blocked()) {
        clear();
        return;
    }
    if (load<int32_t>(entry() + kEntryId) == 549) {
        set_turn(load<uint32_t>(ai + kAiTurn));
        spread_turn(frames);
        set_step(offset, frames);
        return;
    }
    const int32_t id = load<int32_t>(entry() + kEntryId);
    if (id >= 549 && !(id > 638)) {
        clear();
        return;
    }
    const uint32_t phaseCode = load<uint8_t>(context_word(kContextPhaseCode) + kPhaseCodeByte);
    if (phaseCode == 30 || phaseCode == 31) {
        const uint32_t receiver = load<uint32_t>(context_word(kContextMatch) + kMatchReceiver);
        const uint32_t receiverAi = load<uint32_t>(context_word(kContextPlayers + 4 * receiver) + kPlayerAi);
        if (load<int32_t>(receiverAi + kAiMark) == load<int8_t>(player + kPlayerNumber)) {
            clear();
            return;
        }
    }
    set_turn(load<uint32_t>(slot + kSlotTurnSource));
    spread_turn(frames);
    set_step(offset, frames);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C069B70, ai_formation_step, game::player::formation_step)
