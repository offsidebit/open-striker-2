// HUD messages drawn as models by index (model_draw_index_saved_mtx). Several messages get
// a second model, 28847, drawn after them - except while bit 0x20 is set in
// either of the match record's words at +0x40/+0x64 and the word at 0C2855CC
// is clear.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kDrawModel = 0x0C11462A;   // model_draw_index_saved_mtx(model): draws a model by index
constexpr uint32_t kOverlayModel = 28847;

void show_message(ContextPointer context, uint32_t model) {
    constexpr uint32_t kOverride = 0x0C2855CC;
    constexpr uint32_t kRecordFlagsA = 0x40, kRecordFlagsB = 0x64, kNoOverlayFlag = 0x20;
    GuestFrame frame(8);   // one saved register and pr
    if (load<uint32_t>(kOverride) == 0) {
        const uint32_t record = match::MatchRecord(context).address();
        const uint32_t flags = load<uint32_t>(record + kRecordFlagsA) | load<uint32_t>(record + kRecordFlagsB);
        if ((flags & kNoOverlayFlag) == kNoOverlayFlag) {
            call_game(kDrawModel, model);
            return;
        }
    }
    call_game(kDrawModel, model);
    call_game(kDrawModel, kOverlayModel);
}

}  // namespace

// The model of a stadium object, chosen by the object's kind byte (kinds from 4, models from the s16 table at
// 0C17AA6C). Here the overlay model is drawn first, under the same condition as above, and never for kind 12.
void show_object_message(ContextPointer context, uint32_t object) {
    constexpr uint32_t kOverride = 0x0C2855CC;
    constexpr uint32_t kRecordFlagsA = 0x40, kRecordFlagsB = 0x64, kNoOverlayFlag = 0x20;
    constexpr uint32_t kKindModels = 0x0C17AA6C;
    constexpr uint8_t kFirstKind = 4, kKindWithoutOverlay = 12;
    {
        GuestFrame frame(8);   // pr and the object
        bool overlay = true;
        if (load<uint32_t>(kOverride) == 0) {
            const uint32_t record = match::MatchRecord(context).address();
            const uint32_t flags = load<uint32_t>(record + kRecordFlagsB) | load<uint32_t>(record + kRecordFlagsA);
            overlay = (flags & kNoOverlayFlag) != kNoOverlayFlag;
        }
        if (overlay && load<uint8_t>(object) != kKindWithoutOverlay) call_game(kDrawModel, kOverlayModel);
    }
    const uint32_t kind = load<uint8_t>(object);
    tail_call_game(kDrawModel, static_cast<int32_t>(load<int16_t>(kKindModels + 2 * (kind - kFirstKind))));
}

void show_message_63e5(ContextPointer context) { show_message(context, 0x63E5); }
void show_message_64b3(ContextPointer context) { show_message(context, 0x64B3); }
void show_message_6514(ContextPointer context) { show_message(context, 0x6514); }
void show_message_6449(ContextPointer context) { show_message(context, 0x6449); }

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0FAB10, hud_show_msg_63e5, game::hud::show_message_63e5)
VS2_GAME_FUNCTION(0x0C0FAFEC, hud_show_msg_64b3, game::hud::show_message_64b3)
VS2_GAME_FUNCTION(0x0C0F9F14, hud_show_msg_6514, game::hud::show_message_6514)
VS2_GAME_FUNCTION(0x0C0FB810, hud_show_msg_6449, game::hud::show_message_6449)
VS2_GAME_FUNCTION(0x0C0FBE14, hud_show_object_message, game::hud::show_object_message)
