// HUD display record helpers.
//
// The record handled here is the one hud_display_reset passes on (callers hand
// over the word at +0x24 of the current object). Its byte +0 is a state, byte +1
// a mode that the state handlers 0C0934BC / 0C0937C8 may change, byte +3 a value
// set with the state, and the word at +0xA8 a clock word refreshed from the
// real-time clock. The other fields are not identified, so they are named by
// offset.
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

class DisplayRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t word90() const { return at(0x90); }     // u32, cleared to 0
    uint32_t word94() const { return at(0x94); }     // u32, reset to 0xFF
    uint32_t word98() const { return at(0x98); }     // u32, reset to 0xFF
    uint32_t float9c() const { return at(0x9C); }    // float, cleared
    uint32_t floatA0() const { return at(0xA0); }    // float, cleared
    uint32_t floatA4() const { return at(0xA4); }    // float, cleared

    uint8_t state() const { return load<uint8_t>(at(0x00)); }
    void set_state(uint8_t v) const { store<uint8_t>(at(0x00), v); }
    int8_t mode() const { return load<int8_t>(at(0x01)); }
    void set_mode(uint8_t v) const { store<uint8_t>(at(0x01), v); }
    void set_state_value(uint8_t v) const { store<uint8_t>(at(0x03), v); }
    // u16: how far a light transition has progressed, in 256ths (only the low byte is ever set).
    void set_transition(uint32_t v) const { store<uint16_t>(at(0x04), static_cast<uint16_t>(v)); }
    uint32_t clock_address() const { return at(0xA8); }   // u32 clock word written by the clock reader
};

constexpr uint32_t kClearFields = 0x0C093476;     // hud_clear_fields(record)
constexpr uint32_t kReadClock = 0x0C10CED4;       // (address): stores the clock word read from the RTC
constexpr uint32_t kApplyClock = 0x0C09311C;      // hud_display_apply_clock(record, clock word)
constexpr uint32_t kDisplayReadClock = 0x0C0932AC;   // hud_display_read_clock(record)
constexpr uint32_t kStateStep = 0x0C093C18;       // hud_display_state_step(record)
constexpr uint32_t kSetupA = 0x0C0934BC;          // hud_display_load_variant(record, variant 1..3)
constexpr uint32_t kSetupB = 0x0C0937C8;          // hud_display_compute_fields(record, variant 1..3)
constexpr uint32_t kSetShadowScale = 0x0C02BD70;  // thunk to pvr_set_reg_0x74_sign(value); returns 0

}  // namespace

// hud_clear_fields: resets six fields of the record, in the original's order.
void clear_fields(uint32_t recordAddress) {
    constexpr uint32_t kUnset = 0xFF;
    const DisplayRecord record(recordAddress);
    store<uint32_t>(record.word90(), 0);
    store<uint32_t>(record.word98(), kUnset);
    store<uint32_t>(record.word94(), kUnset);
    store<float>(record.floatA4(), 0.0f);
    store<float>(record.floatA0(), 0.0f);
    store<float>(record.float9c(), 0.0f);
}

namespace {

// The per-variant settings tables both setups read (variants 1..3 index them; column 0 is not used).
constexpr uint32_t kRowIndex = 0xAC;                  // u8: row of the two halfword tables
constexpr uint32_t kHalfA = 0x0C1339C4, kHalfB = 0x0C1339DC;   // rows of four s16, one per variant
constexpr uint32_t kWordTables = 0x0C1339F4;          // fifteen tables of four words, 16 bytes apart
constexpr uint32_t kWordCount = 15, kFirstWord = 0x0C;
constexpr uint32_t kFloatTables = 0x0C133AE4;         // seventeen tables of four floats, 16 bytes apart
// Destination of each float table, in the original's order (+0x4C is not written).
constexpr uint32_t kFloatFields[] = {0x48, 0x50, 0x54, 0x58, 0x5C, 0x60, 0x64, 0x68, 0x70,
                                     0x74, 0x78, 0x7C, 0x80, 0x84, 0x88, 0x8C, 0x6C};
constexpr uint32_t kByte2Table = 0x0C133BF4, kByte1Table = 0x0C133BF8;   // u8 per variant: bytes +2 and +1

// The end both setups share (the same instructions in 0C0934BC and 0C0937C8): a nonzero byte +1 becomes the mode
// record's first byte + 1, at most 4; a mode record byte of 12 clears the first three words, the floats
// +0x48/+0x50, the halfword +6, byte +1, and sets +8 to 0xC000; otherwise, with an active slot in the match
// record, the three words and +0x48 take one of two fixed settings (by the global 0C2855CC) and +0x50 becomes 0.
// Finally, while the match state's halfword +8 is nonzero and its halfword +0x0A is 9, the words become 16, +0x48
// 0.32 and +0x50 -5.
void apply_mode_overrides(ContextPointer context, uint32_t record) {
    constexpr uint8_t kModeLimit = 4;
    constexpr uint8_t kModeSpecial = 12;
    constexpr uint8_t kNoActiveSlot = 0xFF;
    constexpr uint32_t kHighlight = 0x0C2855CC;          // u32
    constexpr uint32_t kFloatA = 0x48, kFloatB = 0x50;
    constexpr uint16_t kSpecialHalf8 = 0xC000;
    constexpr float kHighlightFloat = 0x1.3a92a2p-11f;    // 0.0006 as the game stores it (0x3A1D4951)
    constexpr float kPlainFloat = 0x1.0624dcp-11f;        // 0.0005 as the game stores it (0x3A03126E)
    constexpr uint32_t kStateHalf08 = 0x08, kStateHalf0A = 0x0A;   // s16 fields of the match state
    constexpr int16_t kHalf0ASelected = 9;
    constexpr uint32_t kSelectedWord = 16;
    constexpr float kSelectedA = 0.32f, kSelectedB = -5.0f;
    const auto mode_byte = [&] { return load<uint8_t>(load<uint32_t>(context.address + 0x20)); };
    if (load<uint8_t>(record + 1) > 0) {
        store<uint8_t>(record + 1, static_cast<uint8_t>(mode_byte() + 1));
        if (load<uint8_t>(record + 1) > kModeLimit) store<uint8_t>(record + 1, kModeLimit);
    }
    const auto set_words = [&](uint32_t first, uint32_t second, uint32_t third) {
        store<uint32_t>(record + 0x0C, first);
        store<uint32_t>(record + 0x10, second);
        store<uint32_t>(record + 0x14, third);
    };
    if (mode_byte() == kModeSpecial) {
        set_words(0, 0, 0);
        store<float>(record + kFloatA, 0.0f);
        store<float>(record + kFloatB, 0.0f);
        store<uint16_t>(record + 6, 0);
        store<uint16_t>(record + 8, kSpecialHalf8);
        store<uint8_t>(record + 1, 0);
    } else if (match::MatchRecord(context).active_slot() != kNoActiveSlot) {
        float value;
        if (load<uint32_t>(kHighlight) != 0) {
            set_words(0, 0, 128);
            value = kHighlightFloat;
        } else {
            set_words(160, 160, 192);
            value = kPlainFloat;
        }
        store<float>(record + kFloatA, value);
        store<float>(record + kFloatB, 0.0f);
    }
    const uint32_t state = match::MatchContext(context).match_state();
    if (load<int16_t>(state + kStateHalf08) != 0 && load<int16_t>(state + kStateHalf0A) == kHalf0ASelected) {
        set_words(kSelectedWord, kSelectedWord, kSelectedWord);
        store<float>(record + kFloatA, kSelectedA);
        store<float>(record + kFloatB, kSelectedB);
    }
}

}  // namespace

// hud_display_load_variant (0C0934BC): loads variant `variant` (0..3) of the display settings from the
// per-variant tables at 0C1339C4..0C133BF8: the halfwords +6/+8 (from the row chosen by the record's byte
// +0xAC), fifteen words from +0x0C, seventeen floats from +0x48 and the bytes +2/+1, then applies the mode
// overrides (apply_mode_overrides).
void display_load_variant(ContextPointer context, uint32_t recordAddress, uint32_t variant) {
    const uint32_t record = recordAddress;
    const uint32_t slot = variant & 0xFF;
    const auto halfword_row = [&](uint32_t table) { return table + 8 * load<uint8_t>(record + kRowIndex); };
    store<uint16_t>(record + 6, load<uint16_t>(halfword_row(kHalfA) + 2 * slot));
    store<uint16_t>(record + 8, load<uint16_t>(halfword_row(kHalfB) + 2 * slot));
    for (uint32_t i = 0; i < kWordCount; ++i) {
        store<uint32_t>(record + kFirstWord + 4 * i, load<uint32_t>(kWordTables + 16 * i + 4 * slot));
    }
    // Floats are copied as their bit patterns (fmov.s).
    for (uint32_t i = 0; i < sizeof kFloatFields / sizeof kFloatFields[0]; ++i) {
        store<uint32_t>(record + kFloatFields[i], load<uint32_t>(kFloatTables + 16 * i + 4 * slot));
    }
    store<uint8_t>(record + 2, load<uint8_t>(kByte2Table + slot));
    store<uint8_t>(record + 1, load<uint8_t>(kByte1Table + slot));
    apply_mode_overrides(context, record);
}

// hud_display_compute_fields (0C0937C8): the setup of a transition phase. Blends the settings of variant
// `variant` (1..3, the phase being left) towards those of the next variant (variant + 1, 3 wrapping to 1) by the
// record's transition progress p (u16 +4, in 256ths): the halfwords +6/+8 through hud_word_diff_packed, the
// fifteen words through hud_word_diff_high_byte (each keeps the blended byte), the seventeen floats as
// next * (p / 256) + current * (1 - p / 256) through hud_float_fmac_return. Variant 3's halfword +6 is the odd
// one: it blends the next variant's value v from v + 0x4000 instead of from the current variant's value. The
// bytes +2/+1 come from the next variant once p reaches 128, else from the current one. Then the mode overrides
// of hud_display_load_variant (apply_mode_overrides).
void display_compute_fields(ContextPointer context, uint32_t recordAddress, uint32_t variant) {
    constexpr uint32_t kBlendWord = 0x0C093750;     // hud_word_diff_packed(record, from, to): to at p = 0
    constexpr uint32_t kBlendByte = 0x0C093772;     // hud_word_diff_high_byte(record, from, to)
    constexpr uint32_t kBlendFloats = 0x0C093796;   // hud_float_fmac_return(a, b, c, d) = c * a + b * d
    constexpr uint32_t kFrameBytes = 40;   // r8..r13, fr14, fr15, pr and a 4-byte local
    constexpr uint32_t kProgress = 0x04;   // u16
    constexpr uint32_t kVariantMask = 3, kWrappedVariant = 1;
    constexpr uint32_t kOffsetVariant = 3, kOffsetStart = 0x4000;
    constexpr uint32_t kBytesSwitch = 128;
    constexpr float kProgressScale = 256.0f;
    const uint32_t record = recordAddress;
    const uint32_t current = variant & 0xFF;
    uint32_t next = (variant + 1) & kVariantMask;
    if (next == 0) next = kWrappedVariant;
    const float toNext = static_cast<float>(static_cast<int32_t>(load<uint16_t>(record + kProgress))) / kProgressScale;
    const float toCurrent = 1.0f - toNext;
    // The halfwords go to the blend sign-extended (it uses their low 16 bits).
    const auto halfword = [](uint32_t address) {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
    };
    const auto halfword_row = [&](uint32_t table) { return table + 8 * load<uint8_t>(record + kRowIndex); };
    {
        GuestFrame frame(kFrameBytes);
        uint32_t blended;
        if (current == kOffsetVariant) {
            const uint32_t value = halfword(halfword_row(kHalfA) + 2 * next);
            blended = call_game<uint32_t>(kBlendWord, record, value, value + kOffsetStart);
        } else {
            const uint32_t row = halfword_row(kHalfA);
            blended = call_game<uint32_t>(kBlendWord, record, halfword(row + 2 * next), halfword(row + 2 * current));
        }
        store<uint16_t>(record + 6, static_cast<uint16_t>(blended));
        const uint32_t rowB = halfword_row(kHalfB);
        blended = call_game<uint32_t>(kBlendWord, record, halfword(rowB + 2 * next), halfword(rowB + 2 * current));
        store<uint16_t>(record + 8, static_cast<uint16_t>(blended));
        for (uint32_t i = 0; i < kWordCount; ++i) {
            const uint32_t table = kWordTables + 16 * i;
            blended = call_game<uint32_t>(kBlendByte, record, load<uint32_t>(table + 4 * next),
                                          load<uint32_t>(table + 4 * current));
            store<uint32_t>(record + kFirstWord + 4 * i, blended & 0xFF);
        }
        for (uint32_t i = 0; i < sizeof kFloatFields / sizeof kFloatFields[0]; ++i) {
            const uint32_t table = kFloatTables + 16 * i;
            store<float>(record + kFloatFields[i],
                         call_game<float>(kBlendFloats, load<float>(table + 4 * next), load<float>(table + 4 * current),
                                          toNext, toCurrent));
        }
    }
    const uint32_t byteVariant = load<uint16_t>(record + kProgress) >= kBytesSwitch ? next : current;
    store<uint8_t>(record + 2, load<uint8_t>(kByte2Table + byteVariant));
    store<uint8_t>(record + 1, load<uint8_t>(kByte1Table + byteVariant));
    apply_mode_overrides(context, record);
}

// hud_display_reset (0C093294): clears the record's fields, sets the mode byte to 0xFF, refreshes the clock
// and runs one state step (a tail call).
int32_t display_reset(uint32_t recordAddress) {
    constexpr uint8_t kNoMode = 0xFF;
    const DisplayRecord record(recordAddress);
    {
        // Saved r13 and pr.
        GuestFrame frame(8);
        call_game(kClearFields, recordAddress);
        record.set_mode(kNoMode);
        call_game(kDisplayReadClock, recordAddress);
    }
    return tail_call_game<int32_t>(kStateStep, recordAddress);
}

// hud_display_read_clock (0C0932AC): reads the clock word into +0xA8, then hands it to
// hud_display_apply_clock (a tail call). No caller reads a result.
void display_read_clock(uint32_t recordAddress) {
    const DisplayRecord record(recordAddress);
    {
        // Saved r13 and pr.
        GuestFrame frame(8);
        call_game(kReadClock, record.clock_address());
    }
    tail_call_game(kApplyClock, recordAddress, load<uint32_t>(record.clock_address()));
}

namespace {

// The light phases the clock selects (the record's state byte), named after the real-time mode's hours.
// hud_display_state_step loads the settings of a steady phase (0, 1, 2) and of a transition (4, 5, 6).
enum LightPhase : uint8_t {
    kDay = 0,
    kNight = 1,
    kDusk = 2,
    kDayToDusk = 4,
    kDuskToNight = 5,
    kNightToDay = 6,
};

// A clock time in packed BCD (0xHHMMSS) and the phase that begins there.
struct PhaseStart {
    int32_t time;
    LightPhase phase;
};

// The phase of `time`: `first` before the first start, else the phase of the last start reached.
template <size_t N>
LightPhase phase_at(int32_t time, LightPhase first, const PhaseStart (&starts)[N]) {
    LightPhase phase = first;
    for (const PhaseStart& start : starts) {
        if (time < start.time) break;
        phase = start.phase;
    }
    return phase;
}

}  // namespace

// hud_display_apply_clock (0C09311C): sets the record's light phase (byte +0) and transition progress (halfword
// +4, written first) from the clock word, a packed BCD time 0xHHMMSS in the low 24 bits. The clock mode byte at
// 0C2DB4C6 picks the cycle: modes 0 and 1 run a compressed day - its hours masked to 0..1 or 0..3 (mode 1 first
// subtracts 0x060000 from 10:00 on) - with 10-minute transitions, progress = minute units * 256 / 10; mode 2 follows
// the real time of day with 30-minute transitions (dawn 5:30, dusk 16:30 to 19:00), progress = (minutes - 30) *
// 256 / 30. Other modes change nothing.
void display_apply_clock(uint32_t recordAddress, uint32_t clockWord) {
    constexpr uint32_t kClockMode = 0x0C2DB4C6;       // u8
    constexpr uint32_t kBcdToInt = 0x0C093CF2;        // util_bcd_to_int(bcd)
    constexpr uint32_t kTimeMask = 0x00FFFFFF;
    constexpr uint32_t kShortHours = 0x1FFFF, kLongHours = 0x3FFFF;
    constexpr int32_t kLongWrap = 0x100000, kLongWrapBack = 0x60000;
    constexpr uint32_t kMinuteUnits = 0xF, kHalfHourMinutes = 30, kTenMinutes = 10;
    constexpr PhaseStart kShortCycle[] = {
        {0x005000, kDayToDusk}, {0x010000, kDusk},       {0x011000, kDuskToNight},
        {0x012000, kNight},     {0x015000, kNightToDay},
    };
    constexpr PhaseStart kLongCycle[] = {
        {0x015000, kDayToDusk}, {0x020000, kDusk},       {0x022000, kDuskToNight},
        {0x023000, kNight},     {0x025000, kNightToDay},
    };
    constexpr PhaseStart kTimeOfDay[] = {
        {0x053000, kNightToDay}, {0x060000, kDay},         {0x163000, kDayToDusk},
        {0x170000, kDusk},       {0x183000, kDuskToNight}, {0x190000, kNight},
    };
    const DisplayRecord record(recordAddress);
    // Ten-minute transitions advance with the minute's units digit.
    const auto units_progress = [](int32_t time) {
        const uint32_t units = (static_cast<uint32_t>(time) >> 8) & kMinuteUnits;
        return static_cast<uint32_t>(game_div(static_cast<int32_t>(units << 8), kTenMinutes)) & 0xFF;
    };

    int32_t time = static_cast<int32_t>(clockWord & kTimeMask);
    switch (load<uint8_t>(kClockMode)) {
        case 0:
            time &= kShortHours;
            record.set_transition(units_progress(time));
            record.set_state(phase_at(time, kDay, kShortCycle));
            break;
        case 1:
            if (time >= kLongWrap) time -= kLongWrapBack;
            time &= kLongHours;
            record.set_transition(units_progress(time));
            record.set_state(phase_at(time, kDay, kLongCycle));
            break;
        case 2: {
            int32_t minutes;
            {
                // Saved r12, r13 and pr.
                GuestFrame frame(12);
                minutes = call_game<int32_t>(kBcdToInt, (static_cast<uint32_t>(time) >> 8) & 0xFF);
            }
            const uint32_t pastHalfHour = (static_cast<uint32_t>(minutes) - kHalfHourMinutes) & 0xFFFF;
            record.set_transition(
                static_cast<uint32_t>(game_div(static_cast<int32_t>(pastHalfHour << 8), kHalfHourMinutes)) & 0xFF);
            record.set_state(phase_at(time, kNight, kTimeOfDay));
            break;
        }
        default: break;
    }
}

// hud_display_state_step (0C093C18): states 0, 1 and 2 run setup 0C0934BC with variant 1, 3 and 2 and move to
// states 8, 9 and 10 (value 0, 2, 1); states 4, 5 and 6 run setup 0C0937C8 with variant 1, 2 and 3 and move
// to states 12, 13 and 14 (value 3, 4, 5); the other states do nothing. When the mode byte changed, the
// shadow scale register (PVR 0x74, presumably FPU_SHAD_SCALE) is set to 210 for a nonzero mode, else 120,
// in a tail call that returns 0; otherwise the result is the mode byte.
int32_t display_state_step(uint32_t recordAddress) {
    struct Transition {
        uint8_t state;
        uint32_t setup, variant;
        uint8_t next, value;
    };
    constexpr Transition kTransitions[] = {
        {0, kSetupA, 1, 8, 0},  {1, kSetupA, 3, 9, 2},  {2, kSetupA, 2, 10, 1},
        {4, kSetupB, 1, 12, 3}, {5, kSetupB, 2, 13, 4}, {6, kSetupB, 3, 14, 5},
    };
    constexpr int32_t kShadowLight = 120, kShadowDark = 210;
    const DisplayRecord record(recordAddress);
    int8_t modeBefore;
    {
        // Saved r13, pr and the mode byte.
        GuestFrame frame(12);
        modeBefore = record.mode();
        const uint8_t state = record.state();
        for (const Transition& transition : kTransitions) {
            if (transition.state != state) continue;
            call_game(transition.setup, recordAddress, transition.variant);
            record.set_state(transition.next);
            record.set_state_value(transition.value);
            break;
        }
        if (record.mode() == modeBefore) return record.mode();
    }
    return tail_call_game<int32_t>(kSetShadowScale, record.mode() != 0 ? kShadowDark : kShadowLight);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C093476, hud_clear_fields, game::hud::clear_fields)
VS2_GAME_FUNCTION(0x0C093294, hud_display_reset, game::hud::display_reset)
VS2_GAME_FUNCTION(0x0C09311C, hud_display_apply_clock, game::hud::display_apply_clock)
VS2_GAME_FUNCTION(0x0C0932AC, hud_display_read_clock, game::hud::display_read_clock)
VS2_GAME_FUNCTION(0x0C093C18, hud_display_state_step, game::hud::display_state_step)
VS2_GAME_FUNCTION(0x0C0934BC, hud_display_load_variant, game::hud::display_load_variant)
VS2_GAME_FUNCTION(0x0C0937C8, hud_display_compute_fields, game::hud::display_compute_fields)
