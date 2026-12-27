// The team selection screen of a competition. The screen record is the session (competition/records.h) that
// reset_group_record prepares (39 teams in six groups): per entrant a cell {mark, team}, the shuffled team indices and
// a taken flag per team. The session's choosing entrant is the one choosing; entrants from its human count on are
// filled with random teams when the choice is over. The screen runs as a state machine (team_select_screen_step) over
// a set-up page for the entrant and player counts (team_select_setup_step), the choosing (team_select_choose_step) and
// a confirmation dialog; the team grid itself is drawn by its own step (0C08104E).
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "competition/functions.h"
#include "competition/records.h"
#include "gfx/functions.h"
#include "guest.h"
#include "hud/functions.h"
#include "input/functions.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "sound/functions.h"

namespace vs2::game::competition {
namespace {

// Match context.
constexpr uint32_t kContextMatch = 12;                 // word: match record; its s8 +10 is the side
constexpr uint32_t kMatchSide = 10;
constexpr uint32_t kContextClock = 52;                 // word: clock record; s16 +8 is the game state
constexpr uint32_t kClockState = 8;
constexpr uint32_t kContextPressed = 68;               // word: buttons pressed this frame, 16 bits per port

enum ScreenState : int8_t {
    kEntering = 0,
    kOpening = 1,
    kClosing = 2,
    kChoosing = 3,
    kConfirmYes = 4,
    kConfirmNo = 5,
    kLeaving = 6,
    kDone = 7,
};

constexpr int8_t kMarkPlayer = 112;                    // 'p'
constexpr int8_t kNoTeam = -2;
constexpr int8_t kTeamAlsoTaking38 = 39;               // a cell with team 39 also holds team 38
constexpr uint32_t kTeam38 = 38;
constexpr int32_t kOpenFrames = 11;
constexpr int8_t kChooseTransition = 12;
constexpr int32_t kFadeInFrames = 5, kLeaveFrames = 24, kTeamCount = 39, kState2Entrants = 16;
// Game states (the clock record's s16 +8) that change the screen; what each of them is has not been verified.
constexpr int16_t kGameState2 = 2, kGameState3 = 3, kGameState5 = 5, kGameState6 = 6, kGameState7 = 7;
constexpr int16_t kGameState8 = 8;
constexpr int32_t kSharedSide = 2;
constexpr uint32_t kSoundMove = 292, kSoundBack = 290, kSoundConfirmA = 286, kSoundConfirmB = 285;

// Sprite drawing.
constexpr uint32_t kFadeSprite = 17856, kDialogShadow = 17858;
constexpr float kLegendY = 416.0f;
constexpr float kLegendDepth = 0x1.018e72p-9f;         // 0.0019649996 (0x3B00C739)
constexpr float kFadeOrigin = -8.0f, kFadeWidth = 82.0f, kFadeHeight = 62.0f, kFadeFrames = 20.0f;
constexpr float kFadeInDepth = 0x1.02ddfcp-9f;         // 0.00197499944 (0x3B016EFE)
constexpr float kLeaveFadeDepth = 0x1.00e6aep-9f;      // 0.00195999979 (0x3B007357)
constexpr float kDialogDepth = 0x1.023638p-9f;         // 0.00196999963 (0x3B011B1C)
constexpr float kDialogAlpha = 0x1.666666p-1f;         // 0.699999988 (0x3F333333)

struct LegendSprite {
    uint32_t sprite;
    float x;
};
// The button legend at the bottom: the long form while choosing, the short form otherwise.
constexpr LegendSprite kChoosingLegend[] = {
    {21669, 312.0f}, {21673, 336.0f}, {21671, 376.0f}, {21672, 400.0f}, {21675, 472.0f}, {21670, 496.0f},
};
constexpr LegendSprite kShortLegend[] = {{21669, 448.0f}, {21673, 472.0f}, {21671, 512.0f}, {21672, 536.0f}};

int32_t byte_at(uint32_t record, uint32_t offset) { return load<int8_t>(record + offset); }
// The screen record is the session (competition/records.h). The entrant cells, the shuffled list and the taken flags
// are picked by numbers read from memory, so they stay addressed.
Session& as_session(uint32_t record) { return in_game_memory<Session>(record); }
// The session's byte4 is the cursor's group in the team grid.
int32_t cursor_group(uint32_t record) { return static_cast<int8_t>(as_session(record).byte4); }
uint32_t cell(uint32_t record, int32_t entrant) {
    return record + offsetof(Session, entrants) + 2 * static_cast<uint32_t>(entrant);
}
uint32_t taken_flag(uint32_t record, int32_t team) {
    return record + offsetof(Session, taken) + static_cast<uint32_t>(team);
}

void draw(uint32_t sprite, float x, float y, float sx, float sy, float z, float alpha) {
    call::hud_draw_sprite_alpha(sprite, x, y, sx, sy, z, alpha);
}

template <std::size_t N>
void draw_legend(const LegendSprite (&legend)[N]) {
    for (const LegendSprite& s : legend) draw(s.sprite, s.x, kLegendY, 1.0f, 1.0f, kLegendDepth, 1.0f);
}

void draw_fade(uint32_t record, float depth) {
    const float alpha = static_cast<float>(as_session(record).fadeFrame) / kFadeFrames;
    draw(kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight, depth, alpha);
}

// A button at `bit` of each port in the set (1 = port 0, 2 = port 1, 3 = both): port 1's bit is 16 higher.
uint32_t button_mask(uint32_t ports, uint32_t bit) { return (ports & 2) << (bit + 15) | (ports & 1) << bit; }

int16_t game_state(uint32_t context) { return load<int16_t>(load<uint32_t>(context + kContextClock) + kClockState); }

// The side whose controller drives the screen: the chooser in game state 5 (and 6 unless the session's human count is
// 1), both ports (2) in state 8 and, when the human count is above 1, in every state but 7; else the match record's
// side.
int32_t controlling_side(uint32_t record, uint32_t context) {
    const int32_t side = load<int8_t>(load<uint32_t>(context + kContextMatch) + kMatchSide);
    const int16_t state = game_state(context);
    if (state == kGameState5 || (state == kGameState6 && session().humanCount != 1)) {
        return as_session(record).choosingEntrant;
    }
    if (as_session(record).humanCount > 1) {
        if (game_state(context) != kGameState7) return kSharedSide;
    }
    if (game_state(context) == kGameState8) return kSharedSide;
    return side;
}

// The previous entrant chooses again: his team is given back (with team 38 for a team 39 cell) and his cell reset.
void give_back_last_choice(uint32_t record, uint32_t context) {
    as_session(record).choosingEntrant = static_cast<int8_t>(as_session(record).choosingEntrant - 1);
    store<uint8_t>(taken_flag(record, load<int8_t>(cell(record, as_session(record).choosingEntrant) + 1)), 0);
    store<int8_t>(cell(record, as_session(record).choosingEntrant), kMarkPlayer);
    if (load<int8_t>(cell(record, as_session(record).choosingEntrant) + 1) == kTeamAlsoTaking38) {
        as_session(record).taken[kTeam38] = 0;
    }
    store<int8_t>(cell(record, as_session(record).choosingEntrant) + 1, kNoTeam);
    if (game_state(context) == kGameState5 && as_session(record).choosingEntrant == 1) {
        // In game state 5 the first entrant's team stays taken.
        store<uint8_t>(taken_flag(record, load<int8_t>(cell(record, 0) + 1)), 1);
    }
}

// Backs out of the confirmation into the choosing state.
void undo_last_choice(uint32_t record, uint32_t context) {
    give_back_last_choice(record, context);
    as_session(record).screenStep = kChoosing;
    as_session(record).fadeFrame = kChooseTransition;
    call::snd_play_se_command_2(kSoundBack);
}

// The confirmation dialog (states 4 = yes highlighted, 5 = no): fades in over five frames, moves the highlight with
// bit 4 / bit 5, backs out with button 2 (or button 4 on no) and confirms with button 4 on yes.
void confirm_step(uint32_t record, uint32_t context, int32_t side) {
    call::side_controller_class(static_cast<uint32_t>(side));
    const int32_t frames = as_session(record).fadeFrame;
    const float fadeIn = static_cast<float>(frames) / static_cast<float>(kFadeInFrames);
    if (!(frames >= kFadeInFrames)) {
        as_session(record).fadeFrame = static_cast<int8_t>(as_session(record).fadeFrame + 1);
    }
    draw_fade(record, kFadeInDepth);
    draw_legend(kShortLegend);
    const float shadowAlpha = fadeIn * kDialogAlpha;
    draw(kDialogShadow, 174.0f, 126.0f, 36.5f, 22.5f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, 176.0f, 128.0f, 36.0f, 22.0f, kDialogDepth, shadowAlpha);
    call::team_select_grid_step(record);

    const uint32_t ports = static_cast<uint32_t>(side + 1);
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, 4)) != 0 &&
        as_session(record).screenStep == kConfirmNo) {
        as_session(record).screenStep = kConfirmYes;
        call::snd_play_se_command_2(kSoundMove);
    }
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, 5)) != 0 &&
        as_session(record).screenStep == kConfirmYes) {
        as_session(record).screenStep = kConfirmNo;
        call::snd_play_se_command_2(kSoundMove);
    }
    const bool yes = as_session(record).screenStep == kConfirmYes;
    draw(yes ? 21611 : 21607, 248.0f, 160.0f, 1.0f, 1.0f, kLegendDepth, fadeIn);
    draw(yes ? 21606 : 21610, 264.0f, 240.0f, 1.0f, 1.0f, kLegendDepth, fadeIn);

    if (call::input_button_2_free(static_cast<uint32_t>(side)) != 0 ||
        (call::input_button_4_free(static_cast<uint32_t>(side)) != 0 && as_session(record).screenStep == kConfirmNo)) {
        undo_last_choice(record, context);
        return;
    }
    if (call::input_button_4_free(static_cast<uint32_t>(side)) == 0) return;
    if (as_session(record).screenStep != kConfirmYes) return;
    call::snd_play_se_command_2(kSoundConfirmA);
    call::snd_play_se_command_2(kSoundConfirmB);
    as_session(record).screenStep = kLeaving;
}

// After the closing fade: every entrant from the chooser on (up to 16 in game state 2, else up to the entrant
// count) gets the next team of the shuffled list that is not taken (the search wraps modulo 39), and in game
// states 2 and 3 the entrants from the human count on are marked.
void fill_remaining_entrants(uint32_t record, uint32_t context) {
    int32_t last = as_session(record).teamCount;
    int32_t position = 0;
    call::match_shuffle_table_37(record);
    if (game_state(context) == kGameState2) last = kState2Entrants;
    for (int32_t entrant = as_session(record).choosingEntrant; entrant < last; ++entrant) {
        const auto shuffled = [&] { return record + offsetof(Session, shuffled) + static_cast<uint32_t>(position); };
        while (load<uint8_t>(taken_flag(record, load<int8_t>(shuffled()))) != 0) {
            position = game_mod(position + 1, kTeamCount);
        }
        const uint32_t team = shuffled();
        store<int8_t>(cell(record, entrant) + 1, load<int8_t>(team));
        store<int8_t>(cell(record, entrant), kMarkPlayer);
        store<uint8_t>(taken_flag(record, load<int8_t>(team)), 1);
    }
    const int16_t state = game_state(context);
    if (state == kGameState3 || state == kGameState2) {
        for (int32_t entrant = as_session(record).humanCount; entrant < as_session(record).teamCount; ++entrant) {
            store<int8_t>(cell(record, entrant), kMarkPlayer);
        }
    }
}

}  // namespace

// team_select_screen_step @0C08099C(record): returns 1 when the screen is over (state 7, or the end of state 6), else
// 0. States: 0 runs the entry step until it reports done (then 1) and the grid; 1 opens over 12 frames (then 3,
// clearing the cursor, bytes +4/+5); 2 closes back to 0; 3 runs the choosing step and draws the long legend while the
// chooser is from the human count up to below the entrant count in game states 2 and 3 (or is entrant 1 in game state
// 7), else the short one; 4 and 5 are the confirmation dialog; 6 fades out over 24 frames and fills the remaining
// entrants.
int32_t team_select_screen_step(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t side = controlling_side(record, ctx);

    switch (as_session(record).screenStep) {
        case kEntering:
            if (call::team_select_setup_step(record) != 0) as_session(record).screenStep = kOpening;
            call::team_select_grid_step(record);
            draw_legend(kShortLegend);
            return 0;
        case kOpening: {
            call::team_select_setup_step(record);
            call::team_select_grid_step(record);
            const int8_t frames = static_cast<int8_t>(as_session(record).fadeFrame + 1);
            as_session(record).fadeFrame = frames;
            if (!(frames > kOpenFrames)) return 0;
            as_session(record).screenStep = kChoosing;
            as_session(record).byte4 = 0;
            as_session(record).byte5 = 0;
            return 0;
        }
        case kClosing: {
            call::team_select_setup_step(record);
            call::team_select_grid_step(record);
            const int8_t frames = static_cast<int8_t>(as_session(record).fadeFrame - 1);
            as_session(record).fadeFrame = frames;
            if (frames >= 1) return 0;
            as_session(record).screenStep = kEntering;
            as_session(record).byte4 = 0;
            as_session(record).byte5 = 0;
            return 0;
        }
        case kChoosing: {
            call::team_select_choose_step(record);
            const int16_t state = game_state(ctx);
            bool longLegend = false;
            if ((state == kGameState3 || state == kGameState2) &&
                !(as_session(record).humanCount > as_session(record).choosingEntrant) &&
                !(as_session(record).choosingEntrant >= as_session(record).teamCount)) {
                longLegend = true;
            } else if (state == kGameState7 && as_session(record).choosingEntrant == 1) {
                longLegend = true;
            }
            if (longLegend) {
                draw_legend(kChoosingLegend);
            } else {
                draw_legend(kShortLegend);
            }
            return 0;
        }
        case kConfirmYes:
        case kConfirmNo: confirm_step(record, ctx, side); return 0;
        case kLeaving:
            draw_fade(record, kLeaveFadeDepth);
            call::team_select_grid_step(record);
            if (!(as_session(record).fadeFrame >= kLeaveFrames)) {
                as_session(record).fadeFrame = static_cast<int8_t>(as_session(record).fadeFrame + 1);
                return 0;
            }
            fill_remaining_entrants(record, ctx);
            return 1;
        default: return 1;
    }
}

namespace {

constexpr uint32_t kRepeatCounter = 0x0C345FA4;        // s8: frames a direction has been held
constexpr uint32_t kContextHeld = 60;                  // word: buttons held, 16 bits per port
constexpr uint32_t kClockFrames = 44;                  // clock record word: frame counter

constexpr int32_t kNoPad = -2;
constexpr int16_t kGameState1 = 1;
constexpr int32_t kSetupFadeFrames = 12;
constexpr uint32_t kDirections0 = 240, kDirections1 = 0x00780000;  // bits 4..7 of port 0 / (x2) of port 1
constexpr int32_t kRepeatStart = 8, kRepeatPeriod = 8, kRepeatFire = 15;
constexpr uint32_t kButtonUp = 4, kButtonDown = 5, kButtonLeft = 6, kButtonRight = 7;
constexpr uint32_t kSoundCursor = 287;
constexpr int32_t kMinEntrants = 3, kSmallField = 4, kMediumField = 8, kLargeField = 16;
constexpr int8_t kState1Entrants = 32;

constexpr float kDimmed = 0x1.999998p-2f;              // 0.4 (0x3ECCCCCC): alpha of the row not selected
constexpr float kShadowAlpha = 0x1.666666p-1f;         // 0.699999988 (0x3F333333)
constexpr float kBackdropAlpha = 0.25f;
constexpr float kArrowScaleY = 0.75f;
constexpr float kPulseDivisor = 50.0f;
constexpr int32_t kPulsePeriod = 60, kPulseHalf = 30;
constexpr uint32_t kArrowLeft = 21603, kArrowRight = 21604, kCountLabel = 21609, kPlayersLabel = 21608;
constexpr float kArrowLeftX = 264.0f, kArrowRightX = 352.0f;
constexpr float kCountRowY = 184.0f, kPlayersRowY = 256.0f, kPlayersOnlyRowY = 240.0f;
constexpr uint32_t kNumberColumn = 40, kCountNumberRow = 23, kPlayersNumberRow = 32, kPlayersOnlyNumberRow = 30;

// The shared auto-repeat counter: counts the frames a direction of the side's ports is held, restarts at 0 on a
// press and runs 8..15 cyclically once past 8.
void update_repeat_counter(uint32_t context, uint32_t ports) {
    const uint32_t directions = (ports & 1) * kDirections0 | (ports & 2) * kDirections1;
    if ((load<uint32_t>(context + kContextHeld) & directions) != 0) {
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(load<int8_t>(kRepeatCounter) + 1));
    } else {
        store<uint8_t>(kRepeatCounter, 0);
    }
    if ((load<uint32_t>(context + kContextPressed) & directions) != 0) store<uint8_t>(kRepeatCounter, 0);
    if (load<int8_t>(kRepeatCounter) > kRepeatStart) {
        const int32_t held = load<int8_t>(kRepeatCounter);
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>((held - kRepeatStart) % kRepeatPeriod + kRepeatStart));
    }
}

// Whether the button at `bit` acts this frame: pressed with the repeat counter at 0, or held with it at 15.
bool move_requested(uint32_t context, uint32_t ports, uint32_t bit) {
    const uint32_t mask = button_mask(ports, bit);
    if ((load<uint32_t>(context + kContextPressed) & mask) != 0 && load<int8_t>(kRepeatCounter) == 0) return true;
    return (load<uint32_t>(context + kContextHeld) & mask) != 0 && load<int8_t>(kRepeatCounter) == kRepeatFire;
}

// The cursor buttons of the set-up page. The player count row (or game state 1) moves the number of players
// between 1 and the entrant count (2 only with both pads in); in game state 3 the entrant count moves by one
// between 3 (and above the player count) and the number of enabled teams; otherwise it steps between 4, 8 and 16.
void setup_input(uint32_t record, uint32_t context, uint32_t ports, bool bothPads) {
    const auto cursor = [&] { call::snd_play_se_command_2(kSoundCursor); };
    if (as_session(record).byte5 == 1 || game_state(context) == kGameState1) {
        if (move_requested(context, ports, kButtonRight) &&
            !(as_session(record).humanCount >= as_session(record).teamCount) && bothPads) {
            as_session(record).humanCount = static_cast<int8_t>(as_session(record).humanCount + 1);
            cursor();
        }
        if (move_requested(context, ports, kButtonLeft) && as_session(record).humanCount > 1) {
            as_session(record).humanCount = static_cast<int8_t>(as_session(record).humanCount - 1);
            cursor();
        }
    } else if (game_state(context) == kGameState3) {
        if (move_requested(context, ports, kButtonRight) &&
            !(as_session(record).teamCount >= as_session(record).enabledTeams)) {
            as_session(record).teamCount = static_cast<int8_t>(as_session(record).teamCount + 1);
            cursor();
        }
        if (move_requested(context, ports, kButtonLeft) && as_session(record).teamCount > kMinEntrants &&
            as_session(record).teamCount > as_session(record).humanCount) {
            as_session(record).teamCount = static_cast<int8_t>(as_session(record).teamCount - 1);
            cursor();
        }
    } else {
        if (move_requested(context, ports, kButtonRight)) {
            const int32_t entrants = as_session(record).teamCount;
            if (!(entrants >= kMediumField)) {
                as_session(record).teamCount = static_cast<int8_t>(kMediumField);
                cursor();
            } else if (!(entrants >= kLargeField)) {
                as_session(record).teamCount = static_cast<int8_t>(kLargeField);
                cursor();
            }
        }
        if (move_requested(context, ports, kButtonLeft)) {
            if (as_session(record).teamCount > kMediumField && !(as_session(record).humanCount > kMediumField)) {
                as_session(record).teamCount = static_cast<int8_t>(kMediumField);
                cursor();
            } else if (as_session(record).teamCount > kSmallField && !(as_session(record).humanCount > kSmallField)) {
                as_session(record).teamCount = static_cast<int8_t>(kSmallField);
                cursor();
            }
        }
    }
}

// A pulsing cursor arrow: alpha (|((frames + 30) mod 60) - 30| / 50 + 0.4) * fade.
void draw_arrow(uint32_t context, uint32_t sprite, float x, float y, float fade) {
    const int32_t frames = load<int32_t>(load<uint32_t>(context + kContextClock) + kClockFrames);
    const int32_t phase = game_mod(static_cast<int32_t>(static_cast<uint32_t>(frames) + kPulseHalf), kPulsePeriod);
    const float pulse = (std::fabs(static_cast<float>(phase - kPulseHalf)) / kPulseDivisor + kDimmed) * fade;
    draw(sprite, x, y, 1.0f, kArrowScaleY, kLegendDepth, pulse);
}

void draw_number(uint32_t row, uint32_t record, uint32_t offset, float alpha) {
    call::hud_draw_number_alpha(kNumberColumn, row, static_cast<uint32_t>(byte_at(record, offset)), 0u, alpha);
}

// The two rows of game states 2 and 3: the entrant count and the player count, the selected row at full alpha.
void draw_count_rows(uint32_t record, uint32_t context, float fade, bool bothPads) {
    if (as_session(record).byte5 == 0) {
        if (game_state(context) == kGameState3) {
            if (as_session(record).teamCount > kMinEntrants &&
                as_session(record).teamCount > as_session(record).humanCount) {
                draw_arrow(context, kArrowLeft, kArrowLeftX, kCountRowY, fade);
            }
            if (!(as_session(record).teamCount >= as_session(record).enabledTeams)) {
                draw_arrow(context, kArrowRight, kArrowRightX, kCountRowY, fade);
            }
        } else {
            const int32_t entrants = as_session(record).teamCount;
            if (entrants > kSmallField && !(as_session(record).humanCount > entrants / 2)) {
                draw_arrow(context, kArrowLeft, kArrowLeftX, kCountRowY, fade);
            }
            if (!(as_session(record).teamCount >= kLargeField)) {
                draw_arrow(context, kArrowRight, kArrowRightX, kCountRowY, fade);
            }
        }
        const float dimmed = fade * kDimmed;
        draw_number(kCountNumberRow, record, offsetof(Session, teamCount), fade);
        draw_number(kPlayersNumberRow, record, offsetof(Session, humanCount), dimmed);
        draw(kCountLabel, 216.0f, 152.0f, 1.0f, 1.0f, kLegendDepth, fade);
        draw(kPlayersLabel, 208.0f, 224.0f, 1.0f, 1.0f, kLegendDepth, dimmed);
        return;
    }
    if (as_session(record).humanCount > 1) draw_arrow(context, kArrowLeft, kArrowLeftX, kPlayersRowY, fade);
    if (!(as_session(record).humanCount >= as_session(record).teamCount) && bothPads) {
        draw_arrow(context, kArrowRight, kArrowRightX, kPlayersRowY, fade);
    }
    const float dimmed = fade * kDimmed;
    draw_number(kCountNumberRow, record, offsetof(Session, teamCount), dimmed);
    draw_number(kPlayersNumberRow, record, offsetof(Session, humanCount), fade);
    draw(kCountLabel, 216.0f, 152.0f, 1.0f, 1.0f, kLegendDepth, dimmed);
    draw(kPlayersLabel, 208.0f, 224.0f, 1.0f, 1.0f, kLegendDepth, fade);
}

// The single row of the other game states: the player count, with its label as a layer sprite.
void draw_players_row(uint32_t record, uint32_t context, float fade, bool bothPads) {
    call::sprite_layer_alloc(1u, 26u, 19u, kPlayersLabel);
    if (as_session(record).humanCount > 1) draw_arrow(context, kArrowLeft, kArrowLeftX, kPlayersOnlyRowY, fade);
    if (!(as_session(record).humanCount >= as_session(record).teamCount) && bothPads) {
        draw_arrow(context, kArrowRight, kArrowRightX, kPlayersOnlyRowY, fade);
    }
    draw_number(kPlayersOnlyNumberRow, record, offsetof(Session, humanCount), fade);
    if (game_state(context) == kGameState1) as_session(record).teamCount = kState1Entrants;
}

}  // namespace

// team_select_setup_step @0C07FB38(record): the set-up page in front of the team selection, where the number of
// entrants and of players are chosen. Returns 1 when button 4 confirms (with two sounds), else 0; button 2 sets the
// screen state to 7 (leave). The page fades with the fade frame (alpha (12 - frames) / 12) and takes
// input only while the counter is 0; the player count falls back to 1 unless both pads are plugged in. In game
// states 2 and 3 up / down (bits 4 / 5) switch between the entrant count row and the player count row.
int32_t team_select_setup_step(uint32_t record, ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t side = load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide);
    const float fade =
        static_cast<float>(kSetupFadeFrames - as_session(record).fadeFrame) / static_cast<float>(kSetupFadeFrames);
    const uint32_t port0 = call::pad_port_get(0u);
    const uint32_t port1 = call::pad_port_get(1u);
    const bool bothPads = load<int32_t>(port0) != kNoPad && load<int32_t>(port1) != kNoPad;
    call::side_controller_class(static_cast<uint32_t>(side));

    const float shadowAlpha = fade * kShadowAlpha;
    draw(kDialogShadow, 174.0f, 126.0f, 36.5f, 22.5f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, 176.0f, 128.0f, 36.0f, 22.0f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight, kFadeInDepth, fade * kBackdropAlpha);

    const uint32_t ports = static_cast<uint32_t>(side + 1);
    update_repeat_counter(ctx, ports);
    if (as_session(record).fadeFrame == 0) setup_input(record, ctx, ports, bothPads);
    if (!bothPads) as_session(record).humanCount = 1;

    const int16_t state = game_state(ctx);
    if (state == kGameState3 || state == kGameState2) {
        if (as_session(record).fadeFrame == 0) {
            const uint32_t pressed = load<uint32_t>(ctx + kContextPressed);
            if ((pressed & button_mask(ports, kButtonUp)) != 0 || (pressed & button_mask(ports, kButtonDown)) != 0) {
                as_session(record).byte5 = static_cast<int8_t>((as_session(record).byte5 + 1) % 2);
                call::snd_play_se_command_2(kSoundCursor);
            }
        }
        draw_count_rows(record, ctx, fade, bothPads);
    } else {
        draw_players_row(record, ctx, fade, bothPads);
    }

    if (as_session(record).fadeFrame != 0) return 0;
    if (call::input_button_4_free(static_cast<uint32_t>(side)) != 0) {
        call::snd_play_se_command_2(kSoundConfirmB);
        call::snd_play_se_command_2(kSoundConfirmA);
        return 1;
    }
    if (call::input_button_2_free(static_cast<uint32_t>(side)) != 0) {
        as_session(record).screenStep = kDone;
        call::snd_play_se_command_2(kSoundBack);
    }
    return 0;
}

namespace {

constexpr uint32_t kGroupLists = 0x0C25ABDC;          // per group, 11 bytes: s8 team count, then s8 team per item
constexpr uint32_t kGroupListBytes = 11;
constexpr uint32_t kButtonStart = 10;
constexpr uint32_t kSoundGroup = 293, kSoundItem = 292, kSoundRefused = 291;
constexpr int8_t kHiddenBaseTeam = 38, kHiddenTeam = 39;
constexpr int32_t kSkipTakenSteps = 40;
// The hidden team: team 38 chosen with button 4 pressed while bit 3 is held and none of 0x703, on either port.
constexpr uint32_t kHiddenPress0 = 4, kHiddenBlock0 = 1795, kHiddenHold0 = 8;
constexpr uint32_t kHiddenPress1 = 0x00040000, kHiddenBlock1 = 0x07030000, kHiddenHold1 = 0x00080000;

uint32_t group_list(uint32_t record) {
    return kGroupLists + kGroupListBytes * static_cast<uint32_t>(cursor_group(record));
}
int32_t group_size(uint32_t record) { return load<int8_t>(group_list(record)); }
int32_t cursor_team(uint32_t record) {
    return load<int8_t>(group_list(record) + 1 + static_cast<uint32_t>(as_session(record).byte5));
}

// Whether the chooser still has a choice to make: below the first random entrant (or in game states 2 and 3) and
// below the entrant count.
bool chooser_left(uint32_t record, uint32_t context) {
    const int32_t chooser = as_session(record).choosingEntrant;
    if (chooser >= as_session(record).humanCount && game_state(context) != kGameState3 &&
        game_state(context) != kGameState2) {
        return false;
    }
    return !(chooser >= as_session(record).teamCount);
}

// Ends the choosing: the confirmation dialog, highlight on yes, fading in from frame 0.
void open_confirmation(uint32_t record) {
    as_session(record).screenStep = kConfirmYes;
    as_session(record).fadeFrame = 0;
}

bool hidden_team_code(uint32_t context) {
    const uint32_t pressed = load<uint32_t>(context + kContextPressed);
    if ((pressed & kHiddenPress0) != 0 && (load<uint32_t>(context + kContextHeld) & kHiddenBlock0) == 0 &&
        (load<uint32_t>(context + kContextHeld) & kHiddenHold0) != 0) {
        return true;
    }
    return (pressed & kHiddenPress1) != 0 && (load<uint32_t>(context + kContextHeld) & kHiddenBlock1) == 0 &&
           (load<uint32_t>(context + kContextHeld) & kHiddenHold1) != 0;
}

// Whether the team under the cursor may be chosen: not when an earlier entrant has it (in game state 5 only team
// 38 is exclusive) or when it is team 38 and an earlier entrant has team 39.
bool cursor_team_free(uint32_t record, uint32_t context) {
    bool available = true;
    for (int32_t entrant = 0; entrant < as_session(record).choosingEntrant; ++entrant) {
        const uint32_t entry = cell(record, entrant);
        if (game_state(context) == kGameState5) {
            const int8_t team = load<int8_t>(entry + 1);
            if (cursor_team(record) == team && team == kHiddenBaseTeam) available = false;
        } else if (cursor_team(record) == load<int8_t>(entry + 1)) {
            available = false;
        }
        if (load<int8_t>(entry + 1) == kHiddenTeam && cursor_team(record) == kHiddenBaseTeam) available = false;
    }
    return available;
}

// Gives the chooser the team under the cursor (or the hidden team) and marks it taken. The chooser's mark is his
// own index, except for entrant 1 in game state 7, who gets the 'p' mark.
void take_cursor_team(uint32_t record, uint32_t context) {
    const auto set_mark = [&] {
        if (game_state(context) == kGameState7 && as_session(record).choosingEntrant == 1) {
            store<int8_t>(cell(record, as_session(record).choosingEntrant), kMarkPlayer);
        } else {
            const int32_t chooser = as_session(record).choosingEntrant;
            store<uint8_t>(cell(record, chooser), static_cast<uint8_t>(chooser));
        }
    };
    if (hidden_team_code(context) && cursor_team(record) == kHiddenBaseTeam) {
        store<int8_t>(cell(record, as_session(record).choosingEntrant) + 1, kHiddenTeam);
        set_mark();
        store<uint8_t>(taken_flag(record, cursor_team(record)), 1);
        store<uint8_t>(taken_flag(record, kHiddenTeam), 1);
        as_session(record).shownTeam = kHiddenTeam;   // here: 39 once the hidden team was chosen
    } else {
        const uint32_t entry = cell(record, as_session(record).choosingEntrant);
        store<int8_t>(entry + 1, static_cast<int8_t>(cursor_team(record)));
        set_mark();
        store<uint8_t>(taken_flag(record, cursor_team(record)), 1);
    }
    as_session(record).choosingEntrant = static_cast<int8_t>(as_session(record).choosingEntrant + 1);
}

// Moves the cursor past taken teams: 40 steps, each moving to the next item (and group) while the team under the
// cursor is taken.
void skip_taken_teams(uint32_t record) {
    for (int32_t step = kSkipTakenSteps; step != 0; --step) {
        if (load<int8_t>(taken_flag(record, cursor_team(record))) != 1) continue;
        as_session(record).byte5 = static_cast<int8_t>(as_session(record).byte5 + 1);
        if (as_session(record).byte5 >= group_size(record)) {
            as_session(record).byte5 = 0;
            as_session(record).byte4 =
                static_cast<uint8_t>(game_mod(cursor_group(record) + 1, as_session(record).groupCount));
        }
    }
}

void choose_input(uint32_t record, uint32_t context) {
    const int32_t side = controlling_side(record, context);
    call::side_controller_class(static_cast<uint32_t>(side));
    const uint32_t ports = static_cast<uint32_t>(side + 1);
    update_repeat_counter(context, ports);
    if (!chooser_left(record, context)) {
        open_confirmation(record);
        return;
    }

    if (move_requested(context, ports, kButtonLeft)) {
        const int32_t groups = as_session(record).groupCount;
        as_session(record).byte4 = static_cast<uint8_t>(game_mod(cursor_group(record) + groups - 1, groups));
        as_session(record).byte5 = 0;
        call::snd_play_se_command_2(kSoundGroup);
    }
    if (move_requested(context, ports, kButtonRight)) {
        as_session(record).byte4 =
            static_cast<uint8_t>(game_mod(cursor_group(record) + 1, as_session(record).groupCount));
        as_session(record).byte5 = 0;
        call::snd_play_se_command_2(kSoundGroup);
    }
    if (move_requested(context, ports, kButtonUp)) {
        const int32_t items = group_size(record);
        as_session(record).byte5 = static_cast<int8_t>(game_mod(as_session(record).byte5 + items - 1, items));
        call::snd_play_se_command_2(kSoundItem);
    }
    if (move_requested(context, ports, kButtonDown)) {
        as_session(record).byte5 = static_cast<int8_t>(game_mod(as_session(record).byte5 + 1, group_size(record)));
        call::snd_play_se_command_2(kSoundItem);
    }
    // Start ends the choosing once the players have chosen (in game states 2 and 3), or for entrant 1 in state 7.
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, kButtonStart)) != 0) {
        const bool inState2Or3 = game_state(context) == kGameState3 || game_state(context) == kGameState2;
        if ((inState2Or3 && as_session(record).choosingEntrant >= as_session(record).humanCount) ||
            (game_state(context) == kGameState7 && as_session(record).choosingEntrant == 1)) {
            call::snd_play_se_command_2(kSoundConfirmA);
            call::snd_play_se_command_2(kSoundConfirmB);
            open_confirmation(record);
            return;
        }
    }
    if (call::input_button_2_free(static_cast<uint32_t>(side)) != 0) {
        if (as_session(record).choosingEntrant > 0) {
            give_back_last_choice(record, context);
        } else if (game_state(context) == kGameState3 || game_state(context) == kGameState1 ||
                   game_state(context) == kGameState2) {
            as_session(record).byte4 = 0;
            as_session(record).byte5 = 0;
            as_session(record).screenStep = kClosing;
        } else {
            as_session(record).screenStep = kDone;
        }
        call::snd_play_se_command_2(kSoundBack);
        return;
    }
    if (call::input_button_4_free(static_cast<uint32_t>(side)) == 0) return;
    if (cursor_team_free(record, context)) {
        call::snd_play_se_command_2(kSoundConfirmA);
        call::snd_play_se_command_2(kSoundConfirmB);
        take_cursor_team(record, context);
        if (chooser_left(record, context)) skip_taken_teams(record);
    } else {
        call::snd_play_se_command_2(kSoundRefused);
    }
    if (!chooser_left(record, context)) open_confirmation(record);
}

}  // namespace

// team_select_choose_step @0C08035C(record): one frame of the choosing state. The cursor moves over the team grid
// (left / right: group, up / down: team in the group; the shared repeat counter repeats held directions); button 4
// gives the chooser the team under the cursor when it is free (else sound 291) and moves the cursor past taken
// teams, button 2 takes back the last choice (or leaves the screen: state 2 in game states 1 to 3, else 7) and start
// ends the choosing early where allowed. When no chooser is left the confirmation dialog opens. Ends with a tail
// jump to the grid step.
void team_select_choose_step(uint32_t record, ContextPointer context) {
    choose_input(record, context.address);
    call::team_select_grid_step.tail(record);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C07FB38, team_select_setup_step, game::competition::team_select_setup_step)
VS2_GAME_FUNCTION(0x0C08035C, team_select_choose_step, game::competition::team_select_choose_step)
VS2_GAME_FUNCTION(0x0C08099C, team_select_screen_step, game::competition::team_select_screen_step)
