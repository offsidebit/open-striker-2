// Per-player AI tests that run every frame for every player (the "active state" test and the chase condition). Both
// take the AI slot record and the player record and read the caller's context object (r14). Field meanings are not
// established; offsets are written out.
#include <cmath>
#include <cstring>

#include "abi.h"
#include "guest.h"
#include "player/player.h"

namespace vs2::game::player {
namespace {

float game_float(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kContextActive = 16;
constexpr uint32_t kContextCurrent = 52;
constexpr uint32_t kContextRecordArray = 76;
constexpr uint32_t kContextRecordArray84 = 84;

constexpr uint32_t kPlayerProfile = 3328;      // pointer to the player's profile record
constexpr uint32_t kProfileRank = 148;         // float
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kWorldOwner = 14504;
constexpr uint32_t kWorldBallOutFlag = 14680;  // byte
constexpr uint32_t kWorldBallOutSign = 14692;  // float
constexpr uint32_t kWorldPending = 15504;      // byte

constexpr uint32_t kTestFlagsFunction = 0x0C0E4C66;     // player_test_flags_0x18
constexpr uint32_t kFieldInactiveFunction = 0x0C0E52A4;  // player_get_field78_inactive
constexpr uint32_t kFieldActiveFunction = 0x0C0E52C2;    // player_get_field78_active
constexpr uint32_t kTargetPriorityFunction = 0x0C0686F4;
constexpr uint32_t kScanTeammateFunction = 0x0C05BA00;

}  // namespace

// Whether the player `player` takes part in the action `slot` describes (1) or not (0). Many small conditions on the
// slot's flag bytes (+40, +42, +43, +208), the player's flag bytes and the current record's counter at +44.
int32_t active_state_test(uint32_t slot, uint32_t player, ContextPointer context) {
    constexpr uint32_t kTableInactive = 0x0C17AE8C;
    constexpr uint32_t kTableActive = 0x0C17AE70;
    GuestFrame frame(20);   // r10-r13 and pr
    const uint32_t profile = load<uint32_t>(player + kPlayerProfile);
    const uint32_t record = load<uint32_t>(context.address + kContextRecordArray +
                                           static_cast<uint32_t>(load<int8_t>(player + 14)) * 4);
    if (load<int8_t>(slot + 40) == 1) return 1;
    if (load<int8_t>(slot + 43) == 1) return 1;

    const auto player_low_bits = [&](uint32_t mask) {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 12))) & mask;
    };
    const auto current_low_bits = [&](uint32_t mask) {
        return load<uint32_t>(load<uint32_t>(context.address + kContextCurrent) + 44) & mask;
    };
    const auto flagged_without_ready = [&]() {
        // The flags helper reports 1, the slot's byte +208 is clear and bit 8 of the player's word +24 is clear.
        return call_game<uint32_t>(kTestFlagsFunction, player) == 1 && load<int8_t>(slot + 208) == 0 &&
               ((load<uint32_t>(player + 24) >> 8) & 1) == 0;
    };

    do {   // leaving the loop early continues at the final checks
        if (load<int8_t>(player + 13) == 0) {
            const uint32_t world = load<uint32_t>(context.address + kContextWorld);
            const int32_t code = load<float>(world + kWorldBallOutSign) > 0.0f ? load<int8_t>(record + 60)
                                                                             : load<int8_t>(record + 61);
            if (code == 3) break;
            const uint32_t current = load<uint32_t>(context.address + kContextCurrent);
            if (load<int16_t>(current + 16) != 2) break;
            if (player_low_bits(3) == current_low_bits(3)) break;
            if (flagged_without_ready()) break;
            if (call_game<uint32_t>(kTargetPriorityFunction, slot, player) == 1) break;
            return 0;
        }
        if (load<int8_t>(slot + 42) == 1) break;
        if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 12))) ==
            load<uint32_t>(record + 776)) break;
        if (load<int8_t>(player + 3775) == 1) break;
        if (load<int8_t>(profile + 964) != load<int8_t>(profile + 965)) break;
        const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
        if (!(game_float(0x42057AE1) > std::fabs(load<float>(ball + 8)))) {
            if (player_low_bits(3) == current_low_bits(3)) break;
        }
        const uint32_t ball_again = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
        if (game_float(0x42057AE1) > std::fabs(load<float>(ball_again + 8))) {
            if (player_low_bits(1) == current_low_bits(1)) break;
        }
        if (static_cast<int8_t>(call_game<uint32_t>(kFieldInactiveFunction, profile)) != 0) {
            const int32_t index = load<int8_t>(profile + 120);
            if (load<int8_t>(kTableInactive + static_cast<uint32_t>(index)) == 0) break;
        }
        if (static_cast<int8_t>(call_game<uint32_t>(kFieldActiveFunction, profile)) != 0) {
            const int32_t index = load<int8_t>(profile + 120);
            if (load<int8_t>(kTableActive + static_cast<uint32_t>(index)) == 0) break;
        }
        if (flagged_without_ready()) break;
        if (call_game<uint32_t>(kTargetPriorityFunction, slot, player) != 1) return 0;
    } while (false);

    if (load<uint8_t>(profile + 24) != 3) return 1;
    if (load<uint8_t>(load<uint32_t>(slot) + 19) != 3) return 1;
    if (load<uint32_t>(load<uint32_t>(context.address + kContextActive)) == 0) return 1;
    return call_game<uint32_t>(kTestFlagsFunction, player) == 0 ? 0 : 1;
}

// Eligibility test of `player` for the AI slot `slot` (1 eligible, 0 not); `flag` is a selector (1 and 0 have special
// cases). The exclusions run in this order: world state 2, profile float (+148) not below 12, a blocked
// slot/target/owner combination, a profile mode (+964) other than 2, 3, 4, 6 (modes 2/4 and 6 have their own extra
// conditions, 6 calling the range-flag helper), a slot phase (+197) that must be 0 or 3, and last the profile flags
// at +21 and +65 against the match record's word +192.
int32_t eligibility_test(uint32_t slot, uint32_t player, uint32_t flag_in, ContextPointer context) {
    constexpr uint32_t kProfileMode = 964;
    constexpr uint32_t kSlotKind = 137;
    constexpr uint32_t kSlotPhase = 197;
    constexpr uint32_t kWorldEntry = 15496;
    constexpr uint32_t kRangeFlagFunction = 0x0C067F9C;
    constexpr uint32_t kPhaseFunction = 0x0C0630A0;
    GuestFrame frame(20);   // r10-r13 and pr
    const uint32_t profile = load<uint32_t>(player + kPlayerProfile);
    const uint32_t flag = flag_in & 0xFF;
    const uint32_t player_code = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + 12)));
    const auto ball_fast = [&]() {
        const uint32_t ball = load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldBall);
        return load<float>(ball + 20) > game_float(0x405E38E2);
    };

    if (load<int8_t>(load<uint32_t>(context.address + kContextWorld)) == 2) return 0;
    if (!(game_float(0x41400000) > load<float>(profile + kProfileRank))) return 0;
    if (flag == 1 && load<uint8_t>(slot + 208) == 1) return 0;

    const uint32_t target = load<uint32_t>(slot + 68);
    if (target != 0xFFFFFFFF) {
        const uint32_t entry = load<uint32_t>(load<uint32_t>(context.address + 56) + target * 4);
        if (load<uint8_t>(entry + 17) == 17 &&
            load<uint32_t>(load<uint32_t>(context.address + kContextMatch) + 204) == player_code && ball_fast()) {
            return 0;
        }
    }
    const uint32_t active = load<uint32_t>(context.address + kContextActive);
    if (load<uint32_t>(active) == 1 && load<uint32_t>(active + 16) == player_code) {
        if (load<uint8_t>(slot + 200) == 11 && load<uint8_t>(slot + 138) == 1) return 0;
        if (load<uint8_t>(slot + 118) == 11) return 0;
    }

    switch (load<uint8_t>(profile + kProfileMode)) {
        case 2:
        case 4: {
            uint32_t match = load<uint32_t>(context.address + kContextMatch);
            if (load<uint32_t>(match + 4) == 1 && player_code == load<uint32_t>(match + 192)) break;
            match = load<uint32_t>(context.address + kContextMatch);
            const uint32_t pending = load<uint32_t>(match + 60);
            if (pending == 0xFFFFFFFE || load<uint32_t>(match + 76) == 0xFFFFFFFE || pending == player_code ||
                load<uint32_t>(match + 76) == player_code) {
                break;
            }
            return 0;
        }
        case 6:
            if (call_game<uint32_t>(kRangeFlagFunction, player) == 1 && ball_fast()) return 0;
            break;
        case 3:
            break;
        default:
            return 0;
    }

    const uint32_t kind = load<uint8_t>(slot + kSlotKind);
    const auto world_entry_type = [&]() {
        return load<uint8_t>(load<uint32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldEntry) + 17);
    };
    bool phase_check = false;
    if (kind == 2) {
        phase_check = true;
    } else if (kind == 1) {
        if (world_entry_type() == 17 || world_entry_type() == 9) phase_check = true;
    }
    if (phase_check) {
        const uint32_t phase = load<uint8_t>(slot + kSlotPhase);
        if (phase == 3) {
            if (call_game<uint32_t>(kPhaseFunction, slot, player, load<uint32_t>(slot + 52)) == 1) return 0;
            store<uint8_t>(slot + kSlotPhase, 0);
        } else if (phase != 0) {
            return 0;
        }
    }
    if (load<int8_t>(profile + 21) == 1 && load<int8_t>(player + 13) != 0 && flag == 0) return 0;
    if (load<int8_t>(profile + 65) == 0) return 0;
    const uint32_t match = load<uint32_t>(context.address + kContextMatch);
    return load<uint32_t>(match + 192) == player_code ? 0 : 1;
}

// Looks for the first entry (12-byte steps from the list at the owner's +8, count at the list header's +28) whose
// signed byte at +0 is at most the player's float at +1184 and whose half-word at +2 (-1: the owner's float +96) is at
// least it; stores that entry in the slot (+148, with byte +43 = 1) and tells the helper to restart the player's
// animation value. Returns 1 when an entry was taken, 0 when none matched or the slot is excluded by its kind
// (+137), its state byte (+44) or the flag combinations tested first.
uint32_t take_matching_entry(uint32_t slot, uint32_t player) {
    constexpr uint32_t kSlotKind = 137;
    constexpr uint32_t kSlotIdByte = 138;
    constexpr uint32_t kSlotWindow = 210;     // half-word
    constexpr uint32_t kSlotMode = 221;
    constexpr uint32_t kPlayerValue = 1184;
    constexpr uint32_t kSetRateFunction = 0x0C0DAE38;
    constexpr uint32_t kWindowCode = 414;
    GuestFrame frame(24);   // r9-r13 and pr
    const uint32_t window = load<uint16_t>(slot + kSlotWindow);
    const uint8_t type = load<uint8_t>(load<uint32_t>(slot + 4) + 17);
    const uint32_t flag = (load<uint32_t>(player + 24) >> 1) & 1;
    const uint32_t mode = load<uint8_t>(slot + kSlotMode);
    if (load<int8_t>(slot + 44) == 1) return 0;

    bool search = false;
    switch (load<uint8_t>(slot + kSlotKind)) {
        case 9: case 11: case 13: case 15:
            if (load<int8_t>(slot + kSlotIdByte) != load<int8_t>(load<uint32_t>(slot + 4) + 17)) {
                search = true;
            } else {
                return 0;
            }
            break;
        case 17: {
            const bool special = (flag == 0 && mode == 1) || (flag == 1 && mode == 0);
            if (special && type == 29 && window != kWindowCode) {
                search = true;
                break;
            }
            if (static_cast<uint32_t>(load<int16_t>(player + 68)) != kWindowCode && window == kWindowCode) {
                search = true;
                break;
            }
            if (type == 30) search = true;
            break;
        }
        default:
            return 0;
    }
    if (!search) return 0;

    uint32_t entry = load<uint32_t>(load<uint32_t>(slot) + 8);
    for (int32_t index = 0;; ++index, entry += 12) {
        const uint32_t header = load<uint32_t>(load<uint32_t>(slot) + 12);
        if (index >= load<int32_t>(header + 28)) break;
        const int32_t upper_raw = load<int16_t>(entry + 2);
        const float upper = upper_raw == -1 ? load<float>(load<uint32_t>(slot) + 96)
                                            : static_cast<float>(upper_raw);
        const float lower = static_cast<float>(load<int8_t>(entry));
        const float value = load<float>(player + kPlayerValue);
        if (lower > value) continue;
        if (value > upper) continue;
        call_game<void>(kSetRateFunction, player, load<float>(player + kPlayerValue));
        store<uint8_t>(slot + 43, 1);
        store<uint32_t>(slot + 148, entry);
        return 1;
    }
    return 0;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05E1E2, ai_active_state_test, game::player::active_state_test)
VS2_GAME_FUNCTION(0x0C070798, ai_take_matching_entry, game::player::take_matching_entry)
VS2_GAME_FUNCTION(0x0C05EBC8, ai_eligibility_test, game::player::eligibility_test)
