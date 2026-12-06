// Setting up the play scene of a match: the play phase for the match mode, the scene's assets and sprite layers by
// the scene step (state +28, counted down), then, once the step has run out, the team banners and the team voices of
// the two sides; and the step that places the two score slots and their sprites.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kSetPlayPhase = 0x0C0BD8FA;          // match_set_play_phase(phase)
constexpr uint32_t kReadStateBytes = 0x0C0F94FA;        // player_read_state_bytes(class record)
constexpr uint32_t kDisplayReset = 0x0C093294;          // hud_display_reset(display)
constexpr uint32_t kClearLayerFlagsThunk = 0x0C0E9070;  // sprite_layer_clear_flags_all_thunk()
constexpr uint32_t kInitSixSlots = 0x0C0EC0FC;          // util_init_six_slots()
constexpr uint32_t kSetModeFromCode = 0x0C0F9590;       // player_set_mode_from_code(class record, code)
constexpr uint32_t kSceneStepHook = 0x0C116BB0;         // match_scene_step_hook_noop(local)
constexpr uint32_t kReleaseSceneHandles = 0x0C0A85F0;   // asset_release_scene_handles()
constexpr uint32_t kSetLayerHandler = 0x0C122ED0;       // sprite_layer_set_handler(layer, handler)
constexpr uint32_t kUpdateAssetSlot = 0x0C0EC33C;       // asset_slot_update(group)
constexpr uint32_t kNoopHook = 0x0C116B60;              // match_noop_hook(side)
constexpr uint32_t kSoundCue12 = 0x0C115F88;            // snd_cue_cmd_12(argument)
constexpr uint32_t kShowBannerPair = 0x0C09A99C;        // hud_show_player_banner_pair()
constexpr uint32_t kReleaseChannel = 0x0C124834;        // snd_channel_release(channel)
constexpr uint32_t kLoadChannelSound = 0x0C1246BC;      // snd_channel_load_sound(sound, channel, volume)

// Fields of the match context (r14).
constexpr uint32_t kContextRecord = 12, kContextClassRecord = 32, kContextDisplay = 36;
// Fields of the match state.
constexpr uint32_t kStateKind = 4;          // s16
constexpr uint32_t kStateMode = 8;          // s16
constexpr uint32_t kStateSetupCounter = 14; // s16
constexpr uint32_t kStateSceneStep = 28;    // word, counted down
// Fields of the match record.
constexpr uint32_t kRecordMode = 8, kRecordPair = 10, kRecordKind = 11;   // bytes
constexpr uint32_t kRecordHomeSide = 34, kRecordAwaySide = 35;            // bytes
constexpr uint32_t kRecordFirstTeam = 44, kRecordSecondTeam = 80;         // s8: the team of each side slot
// Fields of the class record (context +32).
constexpr uint32_t kClassCode = 0, kClassBank = 10, kClassTeams = 5;      // bytes; two team bytes at +5 and +6

constexpr uint32_t kCompetitionRecord = 0x0C2DB094;   // word: its s8 +73 is the host team
constexpr uint32_t kCompetitionHost = 73;
constexpr uint32_t kSlotSwapFlag = 0x0C2DCF1C;        // word
constexpr uint32_t kBankIndex = 0x0C2DCEB8;           // word
constexpr uint32_t kBankGroups = 0x0C165254;          // u32 asset group per bank
constexpr uint32_t kSelectedSides = 0x0C2E46FC;       // two words, set to -2
constexpr uint32_t kSelectedSidesFlag = 0x0C2E4735;   // byte
constexpr uint32_t kPendingWord = 0x0C2855CC;         // word: 1 = the second voice set
constexpr uint32_t kTeamChants = 0x0C1A0194;          // u32 sound per team
constexpr uint32_t kTeamVoices = 0x0C1A00F4;          // u32 sound per team
constexpr int32_t kVoiceTeamA = 38, kVoiceTeamB = 39; // the last two teams, with voices of their own

int16_t state_s16(ContextPointer context, uint32_t offset) {
    return load<int16_t>(MatchContext(context).match_state() + offset);
}
uint32_t match_record(ContextPointer context) { return load<uint32_t>(context.address + kContextRecord); }
uint32_t class_record(ContextPointer context) { return load<uint32_t>(context.address + kContextClassRecord); }
bool cup_final_mode(int32_t mode) { return mode == 13 || mode == 14 || mode == 15; }
uint32_t word_entry(uint32_t table, int32_t index) { return load<uint32_t>(table + 4 * static_cast<uint32_t>(index)); }

}  // namespace

// match_scene_play_setup @0C097DFA: sets the play phase for the match mode (23 versus, 24 cup with the class record's
// state bytes read, 25 the cup finals, else 0), then by the scene step (state +28): 45 resets the display and the
// sprite layers, initialises the six slots (unless mode 2 with the swap flag set), sets the class record's mode from
// its code and marks the sides unselected; 44 runs the step hook on a local; 15 releases the scene handles and, in the
// pause between periods, swaps the asset group with layers 2 and 3 switched off; 12 loads the class record's bank
// group; 2 runs the no-op hook. Then counts the step down; when it was 0: cue 12, and unless the state's kind is 1,
// the team bytes for the finals, the banner pair and - in the pause - the team voices; finally counts state +14 up.
void scene_play_setup(ContextPointer context) {
    GuestFrame frame(52);   // saved r8..r13 and pr, 24 bytes of locals
    constexpr uint32_t kHookLocal = 4;
    store<uint32_t>(frame[kHookLocal], 0);

    const int32_t mode = state_s16(context, kStateMode);
    if (mode == 1 || mode == 12) {
        call_game(kSetPlayPhase, mode == 1 ? 23u : 24u);
        call_game(kReadStateBytes, class_record(context));
    } else {
        call_game(kSetPlayPhase, cup_final_mode(state_s16(context, kStateMode)) ? 25u : 0u);
    }
    const bool pause = state_s16(context, kStateKind) == 3;

    const uint32_t state = MatchContext(context).match_state();
    switch (load<uint32_t>(state + kStateSceneStep)) {
        case 45: {
            const int32_t kind = state_s16(context, kStateKind);
            if (kind != 5 && kind != 8) call_game(kDisplayReset, load<uint32_t>(context.address + kContextDisplay));
            call_game(kClearLayerFlagsThunk);
            if (state_s16(context, kStateKind) != 2 || load<uint32_t>(kSlotSwapFlag) == 0) call_game(kInitSixSlots);
            const uint32_t classes = class_record(context);
            call_game(kSetModeFromCode, classes,
                      static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(classes + kClassCode))));
            constexpr int32_t kNone = -2;
            if (state_s16(context, kStateMode) != 0 || (load<int8_t>(match_record(context) + kRecordMode) == 0 &&
                                                         load<int8_t>(match_record(context) + kRecordKind) == 0)) {
                store<int32_t>(kSelectedSides, kNone);
                store<uint8_t>(kSelectedSidesFlag, 0);
            }
            store<int32_t>(kSelectedSides + 4, kNone);
            break;
        }
        case 44: call_game(kSceneStepHook, frame[kHookLocal]); break;
        case 15:
            call_game(kReleaseSceneHandles);
            if (!pause) break;
            call_game(kSetLayerHandler, 2u, 2u);
            call_game(kSetLayerHandler, 3u, 2u);
            call_game(kUpdateAssetSlot, cup_final_mode(state_s16(context, kStateMode)) ? 45u : 10u);
            call_game(kSetLayerHandler, 2u, 0u);
            call_game(kSetLayerHandler, 3u, 0u);
            break;
        case 12: {
            const uint32_t bank = load<uint8_t>(class_record(context) + kClassBank);
            store<uint32_t>(kBankIndex, bank);
            call_game(kUpdateAssetSlot, load<uint32_t>(kBankGroups + 4 * bank));
            break;
        }
        case 2:
            if (load<uint32_t>(frame[kHookLocal]) != 0) break;
            if (load<uint8_t>(match_record(context) + kRecordKind) != 4) break;
            call_game(kNoopHook, static_cast<uint32_t>(load<int8_t>(match_record(context) + kRecordPair)) ^ 1);
            break;
        default: break;
    }

    {
        const uint32_t stepWord = MatchContext(context).match_state() + kStateSceneStep;
        const uint32_t step = load<uint32_t>(stepWord);
        store<uint32_t>(stepWord, step - 1);
        if (step != 0) return;
    }
    call_game(kSoundCue12, 127u);
    if (state_s16(context, kStateKind) != 1) {
        const uint32_t record = match_record(context);
        int32_t firstTeam = load<int8_t>(record + kRecordFirstTeam);
        int32_t secondTeam = load<int8_t>(record + kRecordSecondTeam);
        const int32_t savedFirst = firstTeam, savedSecond = secondTeam;
        if (state_s16(context, kStateMode) >= 13) {
            // In the cup finals both team bytes of the class record name the side that is not the host.
            const auto host = [] { return load<int8_t>(load<uint32_t>(kCompetitionRecord) + kCompetitionHost); };
            const uint32_t side = host() == load<int8_t>(match_record(context) + kRecordFirstTeam) ? kRecordFirstTeam
                                                                                                 : kRecordSecondTeam;
            const uint32_t teams = class_record(context) + kClassTeams;
            const int8_t team = load<int8_t>(match_record(context) + side);
            store<int8_t>(teams + 1, team);
            store<int8_t>(teams, team);
            for (const int32_t voiced : {kVoiceTeamA, kVoiceTeamB}) {
                if (host() != voiced) continue;
                store<int8_t>(class_record(context) + 5, static_cast<int8_t>(voiced));
                store<int8_t>(class_record(context) + 6, static_cast<int8_t>(voiced));
            }
        }
        call_game(kShowBannerPair);
        if (state_s16(context, kStateKind) == 3) {
            // A side whose team is the selected one takes the voice set chosen by the pending word.
            const uint32_t pending = load<uint32_t>(kPendingWord);
            const int32_t chosenVoice = pending == 1 ? kVoiceTeamB : kVoiceTeamA;
            if (load<int8_t>(match_record(context) + kRecordAwaySide) == 0 &&
                static_cast<uint32_t>(firstTeam) == load<uint8_t>(match_record(context) + kRecordHomeSide)) {
                firstTeam = chosenVoice;
            }
            if (load<uint8_t>(match_record(context) + kRecordAwaySide) == 1 &&
                static_cast<uint32_t>(secondTeam) == load<uint8_t>(match_record(context) + kRecordHomeSide)) {
                secondTeam = chosenVoice;
            }
            if (!(secondTeam > kVoiceTeamB)) call_game(kReleaseChannel, 10u);
            if (!(firstTeam > kVoiceTeamB)) call_game(kReleaseChannel, 9u);
            call_game(kReleaseChannel, 6u);
            call_game(kReleaseChannel, 5u);
            call_game(kLoadChannelSound, 516u, 5u, 72u);
            call_game(kLoadChannelSound, 534u, 6u, 8u);
            const uint32_t firstChant = word_entry(kTeamChants, savedFirst);
            const uint32_t secondChant = word_entry(kTeamChants, savedSecond);
            constexpr uint32_t kNoSound = 0xFFFFFFFF;
            if (firstChant != kNoSound) call_game(kLoadChannelSound, firstChant, 7u, 8u);
            if (secondChant != kNoSound && secondChant != firstChant) call_game(kLoadChannelSound, secondChant, 8u, 8u);
            if (!(firstTeam > kVoiceTeamB) && firstTeam >= 0) {
                call_game(kLoadChannelSound, word_entry(kTeamVoices, firstTeam), 9u, 32u);
            }
            if (!(secondTeam > kVoiceTeamB) && secondTeam >= 0 && secondTeam != firstTeam) {
                call_game(kLoadChannelSound, word_entry(kTeamVoices, secondTeam), 10u, 32u);
            }
        }
    }
    const uint32_t counter = MatchContext(context).match_state() + kStateSetupCounter;
    store<int16_t>(counter, static_cast<int16_t>(load<int16_t>(counter) + 1));
}

// match_place_both_slots @0C0A6FB8: clears flag 0 of sprite layer 4, places score slot 4 at the origin and allocates
// its eight sprites (35..42), draws sprite 17856 with an alpha that falls from 1 as the state's frame word (+24)
// grows (1 - frame / 24 / 2), clears flag 0 of layers 0 and 2; past frame 24 it allocates sprite 21065 on layer 2,
// initialises both slot records, clears the record's +60 and +96, marks the current side record's +24, clears
// 0C25B75D and 0C29DD20 and counts the state's step counter up. Always counts the frame word up.
void place_both_slots(ContextPointer context) {
    constexpr uint32_t kClearLayerFlag0 = 0x0C122C3C;   // sprite_layer_clear_flag0_all(layer)
    constexpr uint32_t kSetSlotPosition = 0x0C0EC1DC;   // gfx_set_slot_position(slot, x, y)
    constexpr uint32_t kSpriteAlloc = 0x0C122798;       // sprite_layer_alloc(layer, x, y, sprite)
    constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;   // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)
    constexpr uint32_t kInitBothSlotRecords = 0x0C0ABC1E;
    constexpr uint32_t kStateStepCounter = 6, kStateFrame = 24;
    constexpr uint32_t kSlotLayer = 4;
    constexpr uint32_t kTitleWidth = 0x0C1A984E + 4;    // byte: width of the sprite centred on layer 2
    constexpr uint32_t kSideFlag = 0x0C25B75D, kSideWord = 0x0C29DD20;
    struct SlotSprite {
        uint32_t x, y, sprite;
    };
    constexpr SlotSprite kSlotSprites[] = {{0, 0, 35},  {64, 0, 36},  {0, 32, 37}, {64, 32, 38},
                                           {0, 48, 39}, {64, 48, 40}, {0, 56, 41}, {64, 56, 42}};
    {
        GuestFrame frame(16);   // saved r12, r13, fr15 and pr
        call_game(kClearLayerFlag0, kSlotLayer);
        call_game(kSetSlotPosition, kSlotLayer, 0u, 0u);
        for (const SlotSprite& s : kSlotSprites) call_game(kSpriteAlloc, kSlotLayer, s.x, s.y, s.sprite);

        const int32_t frameCount = load<int32_t>(MatchContext(context).match_state() + kStateFrame);
        float fade = static_cast<float>(frameCount);
        fade /= 24.0f;
        fade *= 0.5f;
        const float alpha = -fade + 1.0f;
        constexpr float kDepth = 0x1.04d55p-9f;   // 0.00199 (0x3B026AA8)
        call_game(kDrawSpriteAlpha, 17856u, -1.0f, -1.0f, 81.0f, 61.0f, kDepth, alpha);
        call_game(kClearLayerFlag0, 0u);
        call_game(kClearLayerFlag0, 2u);

        if (load<int32_t>(MatchContext(context).match_state() + kStateFrame) > 24) {
            const int32_t x = (80 - static_cast<int32_t>(load<uint8_t>(kTitleWidth))) / 2;
            call_game(kSpriteAlloc, 2u, static_cast<uint32_t>(x), 4u, 21065u);
            call_game(kInitBothSlotRecords);
            store<uint8_t>(match_record(context) + 60, 0);
            store<uint8_t>(match_record(context) + 96, 0);
            const uint32_t record = match_record(context);
            const uint32_t side = record + 36 + 36 * signed_index(load<int8_t>(record + kRecordPair));
            store<uint8_t>(side + 24, 1);
            store<uint8_t>(kSideFlag, 0);
            store<uint32_t>(kSideWord, 0);
            const uint32_t counter = MatchContext(context).match_state() + kStateStepCounter;
            store<int16_t>(counter, static_cast<int16_t>(load<int16_t>(counter) + 1));
        }
    }
    const uint32_t frameWord = MatchContext(context).match_state() + kStateFrame;
    store<uint32_t>(frameWord, load<uint32_t>(frameWord) + 1);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C097DFA, match_scene_play_setup, game::match::scene_play_setup)
VS2_GAME_FUNCTION(0x0C0A6FB8, match_place_both_slots, game::match::place_both_slots)
