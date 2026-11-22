// The gate an option of the AI's selector tables has to pass before it is dispatched (called by
// ai_select_and_run_action): heading windows of the option entry against the slot's heading, then a test chosen by
// the slot's requested kind (+197) and its action code (+199).
//
// Takes the AI slot record (`slot`), the player record (`player`), the prepared pair (`prepared`, its first byte a
// zone kind) and the option entry (`entry`: u16 window at +4, kind byte +6, u16 window at +8); the option's row
// (a float at +0) is the stack argument. Field meanings beyond what the tests show are not established; offsets are
// written out.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kChaseAllowed = 0x0C05BC54;       // ai_chase_allowed(slot, player, prepared) -> 1
constexpr uint32_t kPositionGate = 0x0C05C260;       // ai_action_code_position_gate(slot, player, partner) -> 1
constexpr uint32_t kZoneActionCheck = 0x0C05C6E2;    // ai_zone_action_check(slot, player) -> 1
constexpr uint32_t kEntryCodeFitsZone = 0x0C05C78E;  // ai_entry_code_fits_zone(slot, player) -> 1
constexpr uint32_t kCodeAllowed = 0x0C05C99E;        // ai_code_allowed(slot, player) -> 1
constexpr uint32_t kClassify = 0x0C05D1B2;           // ai_classify_by_type(slot, player): category in the low byte

// Match context (r14).
constexpr uint32_t kContextWorld = 4, kContextTeams = 76, kContextPlayers = 196;
constexpr uint32_t kWorldTrackHead = 4;      // word
constexpr uint32_t kWorldBall = 14488;       // word: ball record (float +20 its speed)
constexpr uint32_t kWorldSide14516 = 14516;  // word compared with the player's byte +15
constexpr uint32_t kWorldFlag14680 = 14680;  // signed byte
constexpr uint32_t kWorldCurrent = 15496;    // word: record whose byte +17 is a kind
constexpr uint32_t kWorldFlag15505 = 15505;  // signed byte: non-zero skips the chase heading test
constexpr uint32_t kBallSpeed = 20;
constexpr uint32_t kTeamPartner = 776;       // word: number of the team's partner player
constexpr uint32_t kTeamHeading = 88;        // signed half-word
constexpr uint32_t kTeamSideLow = 60, kTeamSideHigh = 61;   // signed bytes
constexpr uint32_t kTeamLine = 72;           // float, times 47.5 the x of the line between them

// AI slot record.
constexpr uint32_t kSlotHeading = 52;        // word
constexpr uint32_t kSlotRequestedKind = 197, kSlotActionCode = 199;

// Player record and its AI record.
constexpr uint32_t kPlayerTeamSlot = 14, kPlayerPartnerTeam = 15;
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
constexpr uint32_t kPlayerAi = 0xD00;
constexpr uint32_t kAiChaseHeading = 132, kAiHeading240 = 240, kAiHeading244 = 244;   // signed half-words
constexpr uint32_t kAiKind = 180;            // word: kind (4, 8) and flag bits
constexpr uint32_t kAiLimit248 = 248, kAiLimit252 = 252;   // floats

// Option entry.
constexpr uint32_t kEntryChaseWindow = 4, kEntryKind = 6, kEntryWindow = 8;   // u16, byte, u16
constexpr uint16_t kNoWindow = 32767;

constexpr uint32_t kAiFlagWideWindow = 0x4;  // bit of the AI kind word widening the windows
constexpr uint32_t kAiFlag120 = 0x20;
constexpr uint32_t kWideWindow = 8192;       // 45 degrees
constexpr int32_t kNarrowGap = 10922, kWideGap = 24575, kSideGap = 16383;
constexpr float kFastBall = 0x1.371C70p+4f;  // game value 19.4444427
constexpr int32_t kEarlyTrack = 25;
constexpr float kNearSquared = 121.0f;       // 11 squared
constexpr float kCentreBand = 0x1.633332p+3f;   // game value 11.0999994
constexpr float kLineScale = 47.5f;
constexpr float kRowLimit15 = 15.0f;

int32_t widen(int8_t value) { return value; }

// |a - b| of two headings, taken as a signed half-word and then as an unsigned one.
int32_t heading_gap(uint32_t a, uint32_t b) {
    const int32_t difference = static_cast<int16_t>(a - b);
    return static_cast<int32_t>(static_cast<uint32_t>(difference >= 0 ? difference : -difference) & 0xFFFF);
}

}  // namespace

// ai_candidate_gate_by_kind @0C05BCD8 (see the file comment): 1 when the option may be tried, 0 when not; for
// requested kind 3 the result of the zone or code check the AI record's kind selects.
int32_t candidate_gate_by_kind(uint32_t slot, uint32_t player, uint32_t prepared, uint32_t entry,
                               ContextPointer context) {
    const uint32_t row = stack_argument(0);
    const uint32_t ctx = context.address;
    GuestFrame frame(48);   // fr12, pr and 40 bytes of locals
    const auto team_of = [&](uint32_t teamSlot) {
        return load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(widen(load<int8_t>(player + teamSlot))));
    };
    const uint32_t team = team_of(kPlayerTeamSlot);
    const uint32_t ai = load<uint32_t>(player + kPlayerAi);
    const uint32_t partner =
        load<uint32_t>(ctx + kContextPlayers + 4 * load<uint32_t>(team_of(kPlayerPartnerTeam) + kTeamPartner));
    const auto world = [&]() { return load<uint32_t>(ctx + kContextWorld); };
    const uint8_t code = load<uint8_t>(slot + kSlotActionCode);
    const auto wide_window_flag = [&]() { return (load<uint32_t>(ai + kAiKind) & kAiFlagWideWindow) != 0; };
    const auto chase_allowed = [&]() { return call_game<uint32_t>(kChaseAllowed, slot, player, prepared); };
    const auto zone_kind = [&]() { return load<uint8_t>(prepared); };
    const auto half_word = [](uint32_t address) { return static_cast<uint32_t>(load<int16_t>(address)); };
    const auto slot_heading = [&]() { return load<uint32_t>(slot + kSlotHeading); };

    // Codes 71..73 and 124 never go to zone kinds 4..6.
    if (code == 71 || code == 72 || code == 73 || code == 124) {
        const uint8_t zone = zone_kind();
        if (zone == 5 || zone == 4 || zone == 6) return 0;
    }

    // The chase window (+4, widened for codes 113 and 114): unless the world's flag +15505 is set or the chase is
    // allowed, the AI record's chase heading must lie within it of the slot's heading.
    uint32_t window = load<uint16_t>(entry + kEntryChaseWindow);
    if (wide_window_flag() && (code == 113 || code == 114)) window += kWideWindow;
    if (load<int8_t>(world() + kWorldFlag15505) == 0 && chase_allowed() == 0 &&
        heading_gap(half_word(ai + kAiChaseHeading), slot_heading()) > static_cast<int32_t>(window)) {
        return 0;
    }

    // The entry's own window (+8, none at 32767), by its kind byte +6.
    const auto entry_window_passes = [&]() {
        if (load<uint16_t>(entry + kEntryWindow) == kNoWindow) return true;
        const uint8_t kind = load<uint8_t>(entry + kEntryKind);
        if (kind == 1) {
            return !(heading_gap(slot_heading(), half_word(ai + kAiHeading240)) >
                     static_cast<int32_t>(load<uint16_t>(entry + kEntryWindow)));
        }
        if (kind != 2) return true;

        int32_t kindWindow = load<uint16_t>(entry + kEntryWindow);
        if (wide_window_flag() && load<int8_t>(world() + kWorldFlag14680) == 1 && code != 68 && code != 69) {
            kindWindow += kWideWindow;
        }
        if (code == 68 || code == 69 || code == 73) {
            // Against the team's heading. (Every gap passes: one below 60 degrees cannot exceed 135.)
            const int32_t gap = heading_gap(slot_heading(), half_word(team_of(kPlayerTeamSlot) + kTeamHeading));
            if (gap >= kNarrowGap) return true;
            return !(gap > kWideGap);
        }
        if (code == 74 || code == 75 || code == 76 || code == 113 || code == 114) {
            // A chase keeps the AI record's heading 244 at least 90 degrees away; otherwise it must be within
            // the window and the zone kind must not be 5.
            if (chase_allowed() == 1) return heading_gap(slot_heading(), half_word(ai + kAiHeading244)) >= kSideGap;
            if (heading_gap(slot_heading(), half_word(ai + kAiHeading244)) > kindWindow) return false;
            return zone_kind() != 5;
        }
        return !(heading_gap(slot_heading(), half_word(ai + kAiHeading244)) > kindWindow);
    };
    if (!entry_window_passes()) return 0;

    const auto flag14680 = [&]() { return load<int8_t>(world() + kWorldFlag14680); };
    switch (load<uint8_t>(slot + kSlotRequestedKind)) {
        case 1:
            if (code == 34) return flag14680() == 1 ? 0 : 1;
            return flag14680() == 1 ? 1 : 0;
        case 2: {
            if (code != 35 && flag14680() == 0) return 0;
            const auto row_limit_and_side = [&]() {
                if (!(kRowLimit15 > load<float>(ai + kAiLimit248))) return 0;
                return load<uint32_t>(world() + kWorldSide14516) ==
                               static_cast<uint32_t>(widen(load<int8_t>(player + kPlayerPartnerTeam)))
                           ? 1
                           : 0;
            };
            switch (code) {
                case 57: return 1;   // whatever the AI record's bits 0x60
                case 120:
                case 121: return (load<uint32_t>(ai + kAiKind) & kAiFlag120) != 0 ? 1 : 0;
                case 61:
                    if (load<uint8_t>(load<uint32_t>(world() + kWorldCurrent) + 17) == 39) return 0;
                    return row_limit_and_side();
                case 122: return row_limit_and_side();
                case 35: return flag14680() == 1 ? 0 : 1;
                default: return flag14680() == 1 ? 1 : 0;
            }
        }
        case 3:
            if (load<float>(ai + kAiLimit252) > load<float>(row)) return 0;
            if (call_game<uint32_t>(kPositionGate, slot, player, partner) == 0) return 0;
            switch (load<uint32_t>(ai + kAiKind)) {
                case 4: return static_cast<int32_t>(call_game<uint32_t>(kZoneActionCheck, slot, player));
                case 8: return static_cast<int32_t>(call_game<uint32_t>(kEntryCodeFitsZone, slot, player));
                default: return static_cast<int32_t>(call_game<uint32_t>(kCodeAllowed, slot, player));
            }
        case 7: {
            // A fast ball early on the track stops everything.
            if (load<float>(load<uint32_t>(world() + kWorldBall) + kBallSpeed) > kFastBall &&
                load<int32_t>(world() + kWorldTrackHead) < kEarlyTrack) {
                return 0;
            }
            if (code == 15 || code == 14) {
                // Not within 11 of the team partner.
                const float dx = load<float>(partner + kPlayerX) - load<float>(player + kPlayerX);
                const float dz = load<float>(partner + kPlayerZ) - load<float>(player + kPlayerZ);
                const float dzSquared = dz * dz;
                return kNearSquared > dx * dx + dzSquared ? 0 : 1;
            }
            if (code == 117 || code == 118 || code == 119) {
                if (static_cast<uint8_t>(call_game<uint32_t>(kClassify, slot, player)) != 2) return 1;
                if (!(kCentreBand > std::fabs(load<float>(player + kPlayerZ)))) return 1;
                // The team's side byte for the half of the pitch the player is in.
                const float line = load<float>(team + kTeamLine) * kLineScale;
                const int8_t side = load<float>(player + kPlayerX) > line ? load<int8_t>(team + kTeamSideLow)
                                                                          : load<int8_t>(team + kTeamSideHigh);
                return side == 2 ? 0 : 1;
            }
            return 1;
        }
        default: return 1;
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05BCD8, ai_candidate_gate_by_kind, game::player::candidate_gate_by_kind)
