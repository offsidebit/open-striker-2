// Copying the session (league) record (0C2DA628 -> record) to and from its packed form in the mode record (0C2DAFA0,
// the block the VMU save keeps):
//
//   session record                          packed form
//   +1   s8 team count                      +9
//   +10  s16 pairing count                  +10
//   +6064 39 x {mark, team code}            +12   (78 bytes)
//   +4580 pairings {team a, team b}         +90   3 bytes a pairing: the a-b cell's {for, against, result}
//   +17  head-to-head cells (117 a team)
//   +6278 390 player flags (10 a team)      +2316 2 bits each, four to a byte from the top
//   settings bytes 0C2DB4C9 + 4 * slot      +2416 one word of bit fields: 3, 3, 6 and 6 bits
//
// The settings slot is the context's clock halfword (+52 -> +8) modulo 6.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSessionRecordPointer = 0x0C2DA628;
constexpr uint32_t kSettingsSlots = 0x0C2DB4C9;   // 4 bytes per slot (0C2DB4B4 + 21)
constexpr uint32_t kBuildPairs = 0x0C081C50;      // build_league_pairs(session record) (hud_draw_box_clamped)
constexpr uint32_t kModeSettingC3 = 0x0C1130EE;   // match_mode_setting_column3() (context)
constexpr uint32_t kPhaseStatCode = 0x0C113164;   // match_phase_stat_code() (context)
constexpr uint32_t kModeSettingC2 = 0x0C1131AE;   // match_mode_setting_column2() (context)

// The session record.
constexpr uint32_t kTeamCount = 1, kPairCount = 10, kCells = 17, kRowBytes = 117, kCellBytes = 3;
constexpr uint32_t kMarks = 6064, kPairs = 4580, kPlayerFlags = 6278, kPlayersPerTeam = 10;
// The packed form.
constexpr uint32_t kPackedTeamCount = 9, kPackedPairCount = 10, kPackedMarks = 12, kPackedResults = 90;
constexpr uint32_t kPackedPlayerFlags = 2316, kPackedSettings = 2416;
constexpr uint32_t kMarkBytes = 78, kPlayerFlagCount = 390, kPlayerFlagBytes = 98;

// The settings word's fields (offset from the top << 8 | width) and the slot byte each comes from.
constexpr uint32_t kField3At0 = 0x0003, kField3At3 = 0x0303, kField6At6 = 0x0606, kField6At12 = 0x0C06;
// The player flag fields of a byte, from the top.
constexpr uint32_t kFlagFields[4] = {0x0002, 0x0202, 0x0402, 0x0602};

constexpr uint32_t kClockObject = 52, kClockHalfword = 8;
constexpr int32_t kSlots = 6;

uint32_t session() { return load<uint32_t>(kSessionRecordPointer); }
int32_t byte_at(uint32_t address) { return load<int8_t>(address); }

uint32_t settings_slot(uint32_t context) {
    const int32_t clock = load<int16_t>(load<uint32_t>(context + kClockObject) + kClockHalfword);
    return kSettingsSlots + 4 * static_cast<uint32_t>(game_mod(clock, kSlots));
}

uint32_t cell_address(uint32_t record, int32_t team, int32_t opponent) {
    return record + kCells + static_cast<uint32_t>(team) * kRowBytes + static_cast<uint32_t>(opponent) * kCellBytes;
}

// Player flag `index` of the session record: team index / 10, player index % 10.
uint32_t player_flag_address(int32_t index) {
    return session() + kPlayerFlags + static_cast<uint32_t>(game_div(index, 10)) * kPlayersPerTeam +
           static_cast<uint32_t>(game_mod(index, 10));
}

}  // namespace

// session_unpack (0C0837D0): restores the session record from the packed form at `packed`: the counts and marks
// (counting the teams whose mark is not 'p' into +2), rebuilds the pairings (build_league_pairs), fills both cells
// of every pairing from its packed cell (the b-a cell mirrored: goals swapped, a result 1, 4 or 6 plus one, others
// but 0 and 3 minus one), the settings bytes of the clock's slot, and the player flags.
void session_unpack(uint32_t packed, ContextPointer context) {
    SavedMacl macl;
    constexpr uint32_t kFrameBytes = 40;   // r8..r13, pr, MACL and 8 bytes of locals
    GuestFrame frame(kFrameBytes);
    constexpr int32_t kUnattended = 'p';

    store<uint8_t>(session() + kTeamCount, load<uint8_t>(packed + kPackedTeamCount));
    store<uint16_t>(session() + kPairCount, load<uint16_t>(packed + kPackedPairCount));
    uint32_t attended = 0;
    for (uint32_t offset = 0; offset < kMarkBytes; offset += 2) {
        copy_bytes(session() + kMarks + offset, packed + kPackedMarks + offset, 2);
        if (byte_at(session() + kMarks + offset) != kUnattended) ++attended;
    }
    store<uint8_t>(session() + 2, static_cast<uint8_t>(attended));
    call_game(kBuildPairs, session());

    for (int32_t pair = 0; pair < load<int16_t>(session() + kPairCount); ++pair) {
        const uint32_t teams = session() + kPairs + 2 * static_cast<uint32_t>(pair);
        const int32_t a = byte_at(teams), b = byte_at(teams + 1);
        const uint32_t ab = cell_address(session(), a, b), ba = cell_address(session(), b, a);
        const uint32_t source = packed + kPackedResults + 3 * static_cast<uint32_t>(pair);
        const uint8_t goals_a = load<uint8_t>(source);
        store<uint8_t>(ba + 1, goals_a);
        store<uint8_t>(ab, goals_a);
        const uint8_t goals_b = load<uint8_t>(source + 1);
        store<uint8_t>(ba, goals_b);
        store<uint8_t>(ab + 1, goals_b);
        const int32_t result = byte_at(source + 2);
        if (result == 3 || result == 0) {
            store<uint8_t>(ba + 2, load<uint8_t>(source + 2));
            store<uint8_t>(ab + 2, load<uint8_t>(source + 2));
        } else if (result == 1 || result == 4 || result == 6) {
            store<uint8_t>(ab + 2, load<uint8_t>(source + 2));
            store<uint8_t>(ba + 2, static_cast<uint8_t>(byte_at(source + 2) + 1));
        } else {
            store<uint8_t>(ab + 2, load<uint8_t>(source + 2));
            store<uint8_t>(ba + 2, static_cast<uint8_t>(byte_at(source + 2) - 1));
        }
    }

    const uint32_t ctx = context.address;
    const uint32_t settings = packed + kPackedSettings;
    store<uint8_t>(settings_slot(ctx) + 3, static_cast<uint8_t>(bitfield_extract_u32(settings, kField3At0)));
    store<uint8_t>(settings_slot(ctx) + 0, static_cast<uint8_t>(bitfield_extract_u32(settings, kField3At3)));
    store<uint8_t>(settings_slot(ctx) + 1, static_cast<uint8_t>(bitfield_extract_u32(settings, kField6At6)));
    store<uint8_t>(settings_slot(ctx) + 2, static_cast<uint8_t>(bitfield_extract_u32(settings, kField6At12)));

    // The player flags, four to a byte; the last byte's field is its low two bits read directly.
    int32_t index = 0;
    for (uint32_t byte = 0; byte < kPlayerFlagBytes; ++byte) {
        const uint32_t flags = packed + kPackedPlayerFlags + byte;
        for (uint32_t field = 0; field < 3; ++field) {
            const uint32_t destination = player_flag_address(index);
            const uint32_t value = bitfield_extract_u8(flags, kFlagFields[field]);
            ++index;
            store<uint8_t>(destination, static_cast<uint8_t>(value));
            if (index >= static_cast<int32_t>(kPlayerFlagCount)) return;
        }
        const uint32_t destination = player_flag_address(index);
        ++index;
        store<uint8_t>(destination, static_cast<uint8_t>(byte_at(flags) & 3));
        if (index >= static_cast<int32_t>(kPlayerFlagCount)) return;
    }
}

// session_pack (0C083B40): the reverse of session_unpack into `packed`: the counts, the marks, the a-b cell of every
// pairing, the settings word (match_mode_setting_column3, the slot's byte +0, match_phase_stat_code and
// match_mode_setting_column2) and the player flags (two bits each).
void session_pack(uint32_t packed, ContextPointer context) {
    SavedMacl macl;
    constexpr uint32_t kFrameBytes = 28;   // r8, r10..r13, pr and MACL
    GuestFrame frame(kFrameBytes);

    store<uint8_t>(packed + kPackedTeamCount, load<uint8_t>(session() + kTeamCount));
    store<uint16_t>(packed + kPackedPairCount, load<uint16_t>(session() + kPairCount));
    for (uint32_t offset = 0; offset < kMarkBytes; offset += 2) {
        copy_bytes(packed + kPackedMarks + offset, session() + kMarks + offset, 2);
    }

    for (int32_t pair = 0; pair < load<int16_t>(session() + kPairCount); ++pair) {
        const uint32_t teams = session() + kPairs + 2 * static_cast<uint32_t>(pair);
        const int32_t a = byte_at(teams), b = byte_at(teams + 1);
        const uint32_t destination = packed + kPackedResults + 3 * static_cast<uint32_t>(pair);
        for (uint32_t i = 0; i < kCellBytes; ++i) {
            store<uint8_t>(destination + i, load<uint8_t>(cell_address(session(), a, b) + i));
        }
    }

    const uint32_t settings = packed + kPackedSettings;
    bitfield_store_u32(settings, kField3At0, call_game<uint32_t>(kModeSettingC3, context) & 0xFF);
    bitfield_store_u32(settings, kField3At3, load<uint8_t>(settings_slot(context.address)));
    bitfield_store_u32(settings, kField6At6, call_game<uint32_t>(kPhaseStatCode, context) & 0xFF);
    bitfield_store_u32(settings, kField6At12, call_game<uint32_t>(kModeSettingC2, context) & 0xFF);

    int32_t index = 0;
    for (uint32_t byte = 0; byte < kPlayerFlagBytes; ++byte) {
        const uint32_t flags = packed + kPackedPlayerFlags + byte;
        for (const uint32_t field : kFlagFields) {
            const uint32_t value = static_cast<uint32_t>(byte_at(player_flag_address(index))) & 3;
            bitfield_store_u8(flags, field, value);
            if (++index >= static_cast<int32_t>(kPlayerFlagCount)) return;
        }
    }
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C0837D0, session_unpack, game::competition::session_unpack)
VS2_GAME_FUNCTION(0x0C083B40, session_pack, game::competition::session_pack)
