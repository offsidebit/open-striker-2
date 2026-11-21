// Choosing the rows of a player's speed tables. The player's action code (+0x11, or +0x13 when the team uses its
// second setting) names a row; the team record can redirect it through its slot lists and pick the variant of a row
// by its +0xB4 byte, and a few action codes load the A tables and the B tables from different rows.
#include "abi.h"
#include "guest.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kLoadSpeedTables = 0x0C0C93E4;  // player_load_speed_tables(player, which, row)
constexpr uint32_t kFillB = 0, kFillA = 1, kFillAll = 2;  // which tables a load fills

// Fields of the player.
constexpr uint32_t kPlayerIndex = 4;          // word: the player's index
constexpr uint32_t kPlayerTeam = 12;          // s8: index into MatchContext::team
constexpr uint32_t kPlayerSpecial = 15;       // s8: 1 loads row 23 into every table and nothing else
constexpr uint32_t kPlayerCode = 17;          // s8: the action code, with the team's first setting
constexpr uint32_t kPlayerCodeAlt = 19;       // s8: the action code, with the team's second setting

// Fields of the team record.
constexpr uint32_t kTeamAltSetting = 124;     // s8: non-zero selects the second setting
constexpr uint32_t kTeamVariant = 180;        // s8: 0, 1 or other, picks one of three rows
constexpr uint32_t kTeamOwner = 624;          // word: a player index
constexpr uint32_t kTeamOwnerMode = 628;      // s8: 4 means "no owner"
constexpr uint32_t kTeamPick = 632;           // word: -2 means "none"
constexpr uint32_t kTeamPickSide = 640;       // word: 0 or 1
constexpr uint32_t kTeamPickCodes = 141;      // s8 codes at +141 (side 0) and +145 (side 1)
constexpr uint32_t kTeamPickCodesOther = 145;

// The four setting bytes of a team, at different offsets for its two settings.
struct SettingOffsets {
    uint32_t a, b, c, d;
};
constexpr SettingOffsets kFirstSetting{331, 335, 334, 333};
constexpr SettingOffsets kSecondSetting{125, 128, 127, 129};

// The two slot lists: three slot codes (s8) and, for each, a redirect word (-2: none; below 24 as a byte: the new
// action code; otherwise a row loaded into all four tables).
struct SlotList {
    uint32_t codes, words;
};
constexpr SlotList kSlotListA{130, 560};
constexpr SlotList kSlotListB{134, 588};
constexpr int32_t kSlotCount = 3;
constexpr uint32_t kNoSlot = 0xFFFFFFFEu;
constexpr int8_t kFirstFullRow = 24;

// Bits of the request flags (a byte).
constexpr int32_t kUseSlotListA = 0x08, kUseSlotListB = 0x10, kUseOwner = 0x20, kUsePick = 0x40;
constexpr int32_t kSkipped = 0x02;      // a list or the pick had nothing to apply
constexpr int32_t kRedirected = 0x04;   // a slot list replaced the action code
constexpr int32_t kLoadCode = 0x86;     // load the rows of the action code at the end

constexpr int8_t kSpecialRow = 23;
constexpr int8_t kNoOwner = 4;

void load_rows(uint32_t player, uint32_t which, uint32_t row) { call_game<void>(kLoadSpeedTables, player, which, row); }

// The last load of a choice, made after the frame is gone (the original jumps to the loader).
struct FinalLoad {
    uint32_t which, row;
};

int8_t variant(uint32_t team) { return load<int8_t>(team + kTeamVariant); }

// One of three rows by the team's variant byte (0, 1, anything else).
uint32_t by_variant(uint32_t team, uint32_t row0, uint32_t row1, uint32_t rowOther) {
    const int8_t v = variant(team);
    return v == 0 ? row0 : v == 1 ? row1 : rowOther;
}

bool is_code(uint32_t code, int8_t a, int8_t b) {
    const int8_t c = static_cast<int8_t>(code);
    return c == a || c == b;
}

// Applies one slot list to the action code.
void apply_slot_list(uint32_t player, uint32_t team, const SlotList& list, uint32_t& code, int32_t& flags) {
    for (int32_t slot = 0; slot < kSlotCount; ++slot) {
        if (static_cast<int8_t>(code) != load<int8_t>(team + list.codes + slot)) continue;
        const uint32_t word = load<uint32_t>(team + list.words + 4 * slot);
        if (word == kNoSlot) {
            flags |= kSkipped;
        } else if (static_cast<int8_t>(word) < kFirstFullRow) {
            flags |= kRedirected;
            code = word;
        } else {
            load_rows(player, kFillAll, word);
        }
    }
}

// The team's pick: when the action code is the pick's code on its side, a whole row (45, or 46 on side 1); when it
// is the code of the other side, the rows of a few codes.
void apply_pick(uint32_t player, uint32_t team, uint32_t code, int8_t settingB, int32_t& flags) {
    if (load<uint32_t>(team + kTeamPick) == kNoSlot) {
        flags |= kSkipped;
        return;
    }
    const uint32_t side = load<uint32_t>(team + kTeamPickSide);
    const int8_t code0 = load<int8_t>(team + kTeamPickCodes);
    const int8_t code1 = load<int8_t>(team + kTeamPickCodesOther);
    const int8_t c = static_cast<int8_t>(code);
    if ((side == 0 && c == code0) || (side == 1 && c == code1)) {
        load_rows(player, kFillAll, load<uint32_t>(team + kTeamPickSide) != 0 ? 46 : 45);
        return;
    }
    if (!((side == 0 && c == code1) || (side == 1 && c == code0))) return;

    if (is_code(code, 3, 4)) {
        load_rows(player, kFillA, code);
        load_rows(player, kFillB, variant(team) != 0 ? 29 : code);
    } else if (is_code(code, 19, 20)) {
        load_rows(player, kFillA, code);
        if (settingB == 5) {
            load_rows(player, kFillB, variant(team) == 0 ? 31 : 29);
        } else {
            load_rows(player, kFillB, variant(team) != 0 ? 31 : code);
        }
    } else if (is_code(code, 7, 6)) {
        load_rows(player, kFillA, code);
        load_rows(player, kFillB, variant(team) != 0 ? 36 : 35);
    }
}

// The team's owner: nothing when there is none; rows 17/18 then 34..38 for the owner itself, rows 5 then 32/5/33 for
// everybody else.
void apply_owner(uint32_t player, uint32_t team, int32_t& flags) {
    if (load<int8_t>(team + kTeamOwnerMode) == kNoOwner) {
        flags |= kSkipped;
        return;
    }
    if (load<uint32_t>(team + kTeamOwner) != load<uint32_t>(player + kPlayerIndex)) {
        load_rows(player, kFillA, 5);
        load_rows(player, kFillB, by_variant(team, 32, 5, 33));
        return;
    }
    load_rows(player, kFillA, load<int8_t>(team + kTeamOwnerMode) != 0 ? 18 : 17);
    if (load<uint32_t>(team + kTeamPick) != kNoSlot &&
        load<uint32_t>(team + kTeamPickSide) == static_cast<uint32_t>(load<int8_t>(team + kTeamOwnerMode))) {
        load_rows(player, kFillB, by_variant(team, 34, 35, 36));
    } else {
        load_rows(player, kFillB, by_variant(team, 37, 8, 38));
    }
}

// The rows of the action code itself: the A tables take the code's row (or a replacement), the B tables a row
// chosen by the code, the team setting and the variant. Returns the last load, which the caller makes.
FinalLoad finish_with_code(uint32_t player, uint32_t team, uint32_t code, const int8_t setting[4]) {
    const int8_t a = setting[0], b = setting[1], c = setting[2], d = setting[3];
    const int8_t action = static_cast<int8_t>(code);
    if (action == 14) {
        load_rows(player, kFillA, code);
        return FinalLoad{kFillB, by_variant(team, 24, code, 25)};
    } else if (action == 1 || action == 2 || action == 15 || action == 16) {
        load_rows(player, kFillA, code);
        return FinalLoad{kFillB, by_variant(team, 26, code, 27)};
    } else if (is_code(code, 3, 4)) {
        load_rows(player, kFillA, code);
        return FinalLoad{kFillB, by_variant(team, 28, code, 29)};
    } else if (action == 5 || action == 12 || action == 13) {
        load_rows(player, kFillA, code);
        if (c == 2 && d == 4) {
            return FinalLoad{kFillB, by_variant(team, 34, 35, 36)};
        } else {
            return FinalLoad{kFillB, by_variant(team, 32, code, 33)};
        }
    } else if (is_code(code, 7, 6)) {
        if (d == 5 || (d == 4 && c == 2) || (b == 3 && a != 3)) {
            load_rows(player, kFillA, action == 7 ? 41 : 42);
        } else {
            load_rows(player, kFillA, code);
        }
        return FinalLoad{kFillB, by_variant(team, 34, 35, 36)};
    } else if (is_code(code, 17, 18)) {
        load_rows(player, kFillA, code);
        return FinalLoad{kFillB, by_variant(team, 37, code, 38)};
    } else if (action == 8) {
        load_rows(player, kFillA, code);
        if (a == 2) {
            return FinalLoad{kFillB, by_variant(team, 37, code, 38)};
        } else {
            return FinalLoad{kFillB, by_variant(team, code, code, 38)};
        }
    } else if (is_code(code, 19, 20)) {
        load_rows(player, kFillA, code);
        if (b == 3) {
            return FinalLoad{kFillB, by_variant(team, 30, code, 31)};
        } else {
            return FinalLoad{kFillB, by_variant(team, code, 31, 29)};
        }
    } else if (a == 3 && (is_code(code, 21, 22) || action == 11)) {
        load_rows(player, kFillA, code);
        // Codes 21/22 and code 11 take the variant row for opposite pairings of settings b and c.
        const bool pairing = action == 11 ? (b == 3 && c == 2) || (b == 4 && c == 1)
                                          : (b == 3 && c == 1) || (b == 4 && c == 2);
        if (pairing) {
            const int8_t v = variant(team);
            return FinalLoad{kFillB, v == 0 || v == 1 ? 37u : 8u};
        } else {
            return FinalLoad{kFillB, code};
        }
    } else {
        return FinalLoad{kFillAll, code};
    }
}

// Applies the request's rules (the frame of the original is open). Returns false when nothing remains to load, else
// stores the final load in `last`.
bool choose_rows(uint32_t player, uint32_t flagsArgument, ContextPointer context, FinalLoad& last) {
    const uint32_t team = MatchContext(context).team(load<int8_t>(player + kPlayerTeam));
    const bool second = load<int8_t>(team + kTeamAltSetting) != 0;
    uint32_t code = static_cast<uint32_t>(load<int8_t>(player + (second ? kPlayerCodeAlt : kPlayerCode)));
    const SettingOffsets& offsets = second ? kSecondSetting : kFirstSetting;
    const int8_t setting[4] = {load<int8_t>(team + offsets.a), load<int8_t>(team + offsets.b),
                               load<int8_t>(team + offsets.c), load<int8_t>(team + offsets.d)};

    int32_t flags = static_cast<int8_t>(flagsArgument);
    if (flags & kUseSlotListA) apply_slot_list(player, team, kSlotListA, code, flags);
    if (flags & kUseSlotListB) apply_slot_list(player, team, kSlotListB, code, flags);
    if (flags & kUsePick) apply_pick(player, team, code, setting[1], flags);
    if (flags & kUseOwner) apply_owner(player, team, flags);
    if ((flags & kLoadCode) == 0) return false;
    last = finish_with_code(player, team, code, setting);
    return true;
}

}  // namespace

// player_choose_speed_rows(player, flags): loads the player's speed-table rows for its action code. A player whose
// +0x0F is 1 takes row 23 everywhere. Otherwise the request flags (a byte) select which of the team's slot lists,
// pick and owner rules apply, in that order; when any of the bits 0x02 (set when a rule had nothing to apply), 0x04
// (set when a slot list replaced the code) or 0x80 is set, the rows of the (possibly replaced) action code are loaded
// last.
void choose_speed_rows(uint32_t player, uint32_t flagsArgument, ContextPointer context) {
    if (load<int8_t>(player + kPlayerSpecial) == 1) {
        tail_call_game<void>(kLoadSpeedTables, player, kFillAll, static_cast<uint32_t>(kSpecialRow));
        return;
    }
    FinalLoad last{kFillB, 0};
    {
        constexpr uint32_t kFrameBytes = 48;  // six registers, pr and five words of locals
        const GuestFrame frame(kFrameBytes);
        if (!choose_rows(player, flagsArgument, context, last)) return;
    }
    tail_call_game<void>(kLoadSpeedTables, player, last.which, last.row);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0CA826, player_choose_speed_rows, game::player::choose_speed_rows)
