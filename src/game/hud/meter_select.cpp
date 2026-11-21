// The selection step in front of the HUD meter (hud_meter_select_step): when the current side presses one of three
// buttons, the match state's timer word +28 restarts and the record takes the match record's byte +11 as its selection;
// then the second marker pair is drawn and the tournament bracket (hud_draw_tournament_bracket) with that timer.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"
#include "sh4ctx.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kMarkerSecondPair = 0x0C08C792;   // hud_marker_second_pair()
constexpr uint32_t kDrawMeter = 0x0C108FE2;          // hud_draw_tournament_bracket(record, frames)

// Pad masks: one 44-byte entry per value of a side's list word (controller +0x5C + 4 * side), ANDed with the pad
// word at controller +0x44; words +8, +12 and +16 are the three selecting buttons.
constexpr uint32_t kPadMasks = 0x0C192EC8;
constexpr uint32_t kPadMaskEntry = 44;
constexpr uint32_t kSelectMasks[] = {8, 12, 16};
constexpr uint32_t kSideLists = 0x5C;
constexpr uint32_t kPadWord = 0x44;

constexpr uint32_t kRecordCurrentSide = 10;          // match record: s8
constexpr uint32_t kRecordSelection = 11;            // match record: s8 copied on a press
constexpr uint32_t kStateTimer28 = 28;               // match state: u32 timer, cleared on a press
constexpr uint32_t kMeterSelection = 160;            // meter record: u8 selection

}  // namespace

// hud_meter_select_step @0C1086EE: the three mask words are tested in order against the pad word (loaded once). The
// record argument is kept in the original's stack word; MACL (its multiply included) is restored before the tail
// jump into the meter.
void meter_select_step(uint32_t record, ContextPointer context) {
    const match::MatchContext match(context);
    uint32_t frames;
    {
        SavedMacl macl;          // pushed on entry, popped before the tail jump
        GuestFrame frame(12);    // pr, macl and the record
        store<uint32_t>(frame[0], record);
        const int32_t side = load<int8_t>(load<uint32_t>(context.address + 0x0C) + kRecordCurrentSide);
        const uint32_t list = load<uint32_t>(context.address + kSideLists + 4 * static_cast<uint32_t>(side));
        const uint32_t index = load<uint32_t>(list);
        const uint32_t pad = load<uint32_t>(context.address + kPadWord);
        const uint32_t entry = kPadMasks + multiply_32(kPadMaskEntry, index);
        bool pressed = false;
        for (const uint32_t mask : kSelectMasks) {
            if ((pad & load<uint32_t>(entry + mask)) != 0) {
                pressed = true;
                break;
            }
        }
        if (pressed) {
            store<uint32_t>(match.match_state() + kStateTimer28, 0);
            const int8_t selection = load<int8_t>(load<uint32_t>(context.address + 0x0C) + kRecordSelection);
            store<int8_t>(load<uint32_t>(frame[0]) + kMeterSelection, selection);
        }
        call_game(kMarkerSecondPair);
        frames = load<uint32_t>(match.match_state() + kStateTimer28);
        record = load<uint32_t>(frame[0]);
    }
    tail_call_game(kDrawMeter, record, frames);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C1086EE, hud_meter_select_step, game::hud::meter_select_step)
