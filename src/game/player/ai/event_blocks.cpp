// The 16-byte event block (+208) of an AI record during a match event (the event-mode handlers
// ai_event_mode*_setup). Each handler copies one of a set of preset blocks into it: the players the event team names
// for the event (team words +792, +796 hold their slot numbers) get the preset of their role, everybody else a
// default. A preset is {u16 1, u16 id, float 1.0, float 1.0, word}; some handlers then overwrite its byte +13 (a
// flag, block +221) or its first float (block +212).
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kBlock = 208;           // offset of the event block in the AI record
constexpr uint32_t kBlockSize = 16;
constexpr uint32_t kBlockValue = 212;      // float: first float of the block
constexpr uint32_t kBlockFlag = 221;       // byte: byte +13 of the block

// Preset blocks.
constexpr uint32_t kPresetIdleA = 0x0C12BE50;     // id 0, last word 0 (also the record's initial block)
constexpr uint32_t kPresetIdle = 0x0C12BE80;      // id 0, last word 1
constexpr uint32_t kPresetMode1First = 0x0C12BE90;
constexpr uint32_t kPresetMode1Second = 0x0C12BEA0;
constexpr uint32_t kPresetMode3 = 0x0C12BEB0;
constexpr uint32_t kPresetMode5 = 0x0C12BEC0;
constexpr uint32_t kPresetMode7First = 0x0C12BED0;
constexpr uint32_t kPresetMode7Other = 0x0C12BF00;
constexpr uint32_t kPresetMode4 = 0x0C12BEF0;

// Player record.
constexpr uint32_t kPlayerSlot = 12;     // signed byte: slot number in the team
constexpr uint32_t kPlayerTeamSlot = 13; // signed byte: index into the control record's per-slot tables
constexpr uint32_t kPlayerSide = 14;     // signed byte: side, index into the context's team records
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;  // floats: position

// Team record.
constexpr uint32_t kTeamNamedFirst = 792;   // word: slot number of the first player named for the event
constexpr uint32_t kTeamNamedSecond = 796;  // word: slot number of the second one
constexpr uint32_t kTeamFlagPositive = 58;  // byte: flag value when the deciding coordinate is positive
constexpr uint32_t kTeamFlagOther = 59;     // byte: flag value otherwise

// Match context (r14) and its control record.
constexpr uint32_t kContextControl = 24;    // word: control record
constexpr uint32_t kContextTeams = 76;      // words: team records by side
constexpr uint32_t kControlSide = 8;        // byte: the side the event belongs to
constexpr uint32_t kControlDirection = 32;  // float: its sign picks the team flag of mode 7
constexpr uint32_t kControlSlotActive = 280;  // words by team slot: 1 for players taking part in mode 7
constexpr uint32_t kControlSlotKind = 324;    // bytes by team slot

uint32_t team_of(uint32_t ctx, int32_t side) {
    return load<uint32_t>(ctx + kContextTeams + 4 * static_cast<uint32_t>(side));
}

uint32_t control_record(uint32_t ctx) { return load<uint32_t>(ctx + kContextControl); }

uint32_t event_side(uint32_t ctx) { return load<uint8_t>(control_record(ctx) + kControlSide); }

void set_block(uint32_t ai, uint32_t preset) { copy_struct_words(ai + kBlock, preset, kBlockSize); }

// True when `player` is the team's first named player and belongs to the event's side (mode 3, 4 and 5 test).
bool is_first_named_of_event_side(uint32_t player, uint32_t ctx) {
    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t team = team_of(ctx, side);
    if (load<int32_t>(team + kTeamNamedFirst) != load<int8_t>(player + kPlayerSlot)) return false;
    return static_cast<int32_t>(event_side(ctx)) == side;
}

// Flag byte copied from the team: its +58 byte when `coordinate` is positive, else its +59 byte; stored as 0 or 1.
void set_flag_from_team(uint32_t ai, uint32_t team, float coordinate) {
    const int8_t flag = load<int8_t>(team + (coordinate > 0.0f ? kTeamFlagPositive : kTeamFlagOther));
    store<uint8_t>(ai + kBlockFlag, flag != 0 ? 1 : 0);
}

}  // namespace

// ai_event_block_default: the default block.
void event_block_default(uint32_t ai) { set_block(ai, kPresetIdle); }

// ai_event_block_mode1: event mode 1 - the first and second named players of the event's side get their presets, everybody
// else the record's initial block.
void event_block_mode1(uint32_t ai, uint32_t player, ContextPointer context) {
    GuestFrame frame(8);  // return address and the side byte
    const uint32_t ctx = context.address;
    const uint8_t sideByte = load<uint8_t>(player + kPlayerSide);
    store<uint8_t>(frame[0], sideByte);
    const uint32_t team = team_of(ctx, static_cast<int8_t>(sideByte));
    const uint32_t eventSide = event_side(ctx);
    if (load<int32_t>(team + kTeamNamedFirst) == load<int8_t>(player + kPlayerSlot) &&
        static_cast<int32_t>(load<int8_t>(frame[0])) == static_cast<int32_t>(eventSide)) {
        set_block(ai, kPresetMode1First);
    } else if (load<int32_t>(team + kTeamNamedSecond) == load<int8_t>(player + kPlayerSlot) &&
               static_cast<int32_t>(eventSide) == load<int8_t>(player + kPlayerSide)) {
        set_block(ai, kPresetMode1Second);
    } else {
        set_block(ai, kPresetIdleA);
    }
}

// ai_event_block_mode3: event mode 3 - the first named player of the event's side gets the mode-3 preset.
void event_block_mode3(uint32_t ai, uint32_t player, ContextPointer context) {
    set_block(ai, is_first_named_of_event_side(player, context.address) ? kPresetMode3 : kPresetIdle);
}

// ai_event_block_mode5: event mode 5 - the first named player of the event's side gets the mode-5 preset, with the flag
// set unless the player's x and z have opposite signs (0 > x * z).
void event_block_mode5(uint32_t ai, uint32_t player, ContextPointer context) {
    if (!is_first_named_of_event_side(player, context.address)) {
        set_block(ai, kPresetIdle);
        return;
    }
    set_block(ai, kPresetMode5);
    const float product = load<float>(player + kPlayerX) * load<float>(player + kPlayerZ);
    store<uint8_t>(ai + kBlockFlag, 0.0f > product ? 0 : 1);
}

// ai_event_block_mode7: event mode 7. The first named player of the event's side gets its preset with the team flag chosen
// by the sign of the control record's direction. Players of the other side whose team slot is active in the
// control record get the other preset - with the team flag chosen by the sign of their z when their slot kind is
// 4, 5 or 6 - and everybody else the default; both of those then get a random whole number 0..7 as the block's
// first float.
void event_block_mode7(uint32_t ai, uint32_t player, ContextPointer context) {
    constexpr float kRandomRange = 8.0f;
    constexpr uint32_t kRandomFloat = 0x0C10AA1C;  // rand_float_abs()
    constexpr int32_t kSlotActive = 1;
    constexpr uint8_t kKindFirst = 4, kKindSecond = 5, kKindThird = 6;
    GuestFrame frame(20);  // two saved registers, return address and two bytes
    const uint32_t ctx = context.address;
    const uint8_t sideByte = load<uint8_t>(player + kPlayerSide);
    store<uint8_t>(frame[4], sideByte);
    const uint32_t team = team_of(ctx, static_cast<int8_t>(sideByte));
    store<uint8_t>(frame[0], load<uint8_t>(control_record(ctx) + kControlSide));
    const uint32_t eventSide = load<uint8_t>(frame[0]);
    if (eventSide == static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(frame[4]))) &&
        load<int32_t>(team + kTeamNamedFirst) == load<int8_t>(player + kPlayerSlot)) {
        const float direction = load<float>(control_record(ctx) + kControlDirection);
        set_block(ai, kPresetMode7First);
        set_flag_from_team(ai, team, direction);
        return;
    }
    const auto team_slot = [&] {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerTeamSlot)));
    };
    if (static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(player + kPlayerSide))) != eventSide &&
        load<int32_t>(control_record(ctx) + kControlSlotActive + 4 * team_slot()) == kSlotActive) {
        set_block(ai, kPresetMode7Other);
        const uint8_t kind = load<uint8_t>(control_record(ctx) + kControlSlotKind + team_slot());
        if (kind == kKindFirst || kind == kKindSecond || kind == kKindThird) {
            set_flag_from_team(ai, team, load<float>(player + kPlayerZ));
        }
    } else {
        set_block(ai, kPresetIdle);
    }
    const float roll = call_game<float>(kRandomFloat) * kRandomRange;
    store<float>(ai + kBlockValue, static_cast<float>(static_cast<int32_t>(op_ftrc(roll))));
}

// ai_event_block_mode4: event mode 4 - the first named player of the event's side gets the mode-4 preset.
void event_block_mode4(uint32_t ai, uint32_t player, ContextPointer context) {
    set_block(ai, is_first_named_of_event_side(player, context.address) ? kPresetMode4 : kPresetIdle);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C069320, ai_event_block_default, game::player::event_block_default)
VS2_GAME_FUNCTION(0x0C069334, ai_event_block_mode1, game::player::event_block_mode1)
VS2_GAME_FUNCTION(0x0C0693CC, ai_event_block_mode3, game::player::event_block_mode3)
VS2_GAME_FUNCTION(0x0C069418, ai_event_block_mode5, game::player::event_block_mode5)
VS2_GAME_FUNCTION(0x0C069480, ai_event_block_mode7, game::player::event_block_mode7)
VS2_GAME_FUNCTION(0x0C069648, ai_event_block_mode4, game::player::event_block_mode4)
