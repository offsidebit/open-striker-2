// Per-side checks on the match controller (the context pointer): the team
// records hang off +0x4C (one per side), the match record off +0x0C.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kTeamIndex = 0x00;      // s8: the team's index in the match record's per-team arrays
constexpr uint32_t kTeamActive = 0x78;     // word: zero while the team is not taking part
constexpr uint32_t kTeamTier = 0xB5;       // s8: the tier currently shown (the HUD's selected bar cell)

constexpr uint32_t kRecordKind = 0x09;     // u8 of the match record
constexpr uint32_t kRecordByteA = 0x32;    // s8, compared with kRecordByteB when the kind is 2
constexpr uint32_t kRecordByteB = 0x56;
constexpr uint32_t kRecordValues = 0x10;   // word per team index: the value the tier is derived from
constexpr uint8_t kKindPaired = 2;

}  // namespace

// match_side_tier_changed: 1 when the tier of `side`'s value - 0 from 22 up,
// 1 from 8 up, 2 below - differs from the tier its team shows (byte +0xB5,
// read before the update). Nothing changes (0) while the team is inactive,
// while the record at 0C2E4974's word at +4 is positive, or when the match
// record is of kind 2 and its two bytes at +0x32/+0x56 differ. The value is
// refreshed first by match_update_side_rating.
int32_t side_tier_changed(ContextPointer context, uint32_t sideArgument) {
    constexpr uint32_t kHoldRecord = 0x0C2E4974;
    constexpr uint32_t kHoldCount = 4;
    constexpr uint32_t kUpdateValue = 0x0C0AC908;   // match_update_side_rating(context, team index)
    constexpr int32_t kTier0From = 22, kTier1From = 8;

    const uint32_t team = MatchContext(context).team(sideArgument & 0xFF);
    const uint8_t shownTier = load<uint8_t>(team + kTeamTier);
    if (load<uint32_t>(team + kTeamActive) == 0) return 0;
    if (load<int32_t>(load<uint32_t>(kHoldRecord) + kHoldCount) > 0) return 0;
    const uint32_t record = MatchRecord(context).address();
    if (load<uint8_t>(record + kRecordKind) == kKindPaired &&
        load<int8_t>(record + kRecordByteA) != load<int8_t>(record + kRecordByteB)) {
        return 0;
    }

    {
        GuestFrame frame(12);   // one saved register, pr and a local
        call_game(kUpdateValue, context, static_cast<int32_t>(load<int8_t>(team + kTeamIndex)));
    }
    const auto value = [&] {
        const uint32_t index = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(team + kTeamIndex)));
        return load<int32_t>(MatchRecord(context).address() + kRecordValues + 4 * index);
    };
    int8_t tier;
    if (value() >= kTier0From) {
        tier = 0;
    } else {
        tier = value() >= kTier1From ? 1 : 2;   // the value is read again
    }
    if (tier < 0) return 0;   // as the original's sign test, never taken
    return tier == shownTier ? 0 : 1;
}

// match_pick_active_slot: chooses the match record's active
// slot (+0x23; 0xFF for none) while the state's word at +8 is clear. A slot
// qualifies when it has flag bit 8 or bit 6 (player_get_flag_bit8/6).
//   * mode 0: the current slot (+0x0A) if it qualifies; otherwise, with the
//     byte at +0x0B at 4, the other slot when its state matches the byte at
//     +0x22 and it qualifies;
//   * mode 1: when both slots qualify, slot 1 - or slot 0 while the entry
//     at 0C2E48E0 has code 38 at +0x1E;
//   * mode 2: slot 0 when the match phase is 1 and it qualifies.
void pick_active_slot(ContextPointer context) {
    constexpr uint32_t kGetFlagBit8 = 0x0C0ABB5C, kGetFlagBit6 = 0x0C0ABB74;
    constexpr uint32_t kStateWord8 = 0x08, kStatePhase = 0x04;
    constexpr uint32_t kActiveSlot = 0x23, kWantedState = 0x22, kRecordByte11 = 0x0B;
    constexpr uint32_t kCodeEntry = 0x0C2E48E0, kEntryCode = 0x1E;
    constexpr uint8_t kNone = 0xFF;
    constexpr int8_t kCodeKeepsFirst = 38;
    const MatchContext match(context);
    GuestFrame frame(12);   // two saved registers and pr

    const auto record = [&] { return MatchRecord(context); };
    const auto qualifies = [&](int32_t slot) {
        if (call_game<uint32_t>(kGetFlagBit8, context, static_cast<uint32_t>(slot)) != 0) return true;
        return call_game<uint32_t>(kGetFlagBit6, context, static_cast<uint32_t>(slot)) != 0;
    };
    const auto set_active = [&](int32_t slot) {
        store<uint8_t>(record().address() + kActiveSlot, static_cast<uint8_t>(slot));
    };

    const int32_t other = 1 ^ record().current_slot();
    if (load<int16_t>(match.match_state() + kStateWord8) != 0) return;
    set_active(kNone);

    switch (static_cast<uint8_t>(record().mode())) {
        case 0: {
            if (qualifies(record().current_slot())) {
                set_active(record().current_slot());
                return;
            }
            if (load<uint8_t>(record().address() + kRecordByte11) != 4) return;
            const int8_t wanted = load<int8_t>(record().address() + kWantedState);
            if (record().slot(static_cast<uint32_t>(other)).state() != wanted) return;
            if (!qualifies(other)) return;
            set_active(other);
            return;
        }
        case 1:
            if (!qualifies(0) || !qualifies(1)) return;
            set_active(load<int8_t>(load<uint32_t>(kCodeEntry) + kEntryCode) == kCodeKeepsFirst ? 0 : 1);
            return;
        case 2:
            if (load<int16_t>(match.match_state() + kStatePhase) != 1) return;
            if (!qualifies(0)) return;
            set_active(0);
            return;
        default: return;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0ACDF4, match_side_tier_changed, game::match::side_tier_changed)
VS2_GAME_FUNCTION(0x0C0AD494, match_pick_active_slot, game::match::pick_active_slot)
