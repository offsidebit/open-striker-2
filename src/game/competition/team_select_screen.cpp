// The team selection screen of a competition. The screen record is the group record that reset_group_record
// prepares (39 teams in six groups): per entrant a cell {mark, team} at +6064, the shuffled team indices at +6142
// and a taken flag per team at +6238. Entrant +3 is the one choosing; entrants from +2 on are filled with random
// teams when the choice is over. The screen runs as a state machine (team_select_screen_step) over a set-up page
// for the entrant and player counts (team_select_setup_step), the choosing (team_select_choose_step) and a
// confirmation dialog; the team grid itself is drawn by its own step (0C08104E).
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kEnterStep = 0x0C07FB38;            // team_select_setup_step(record): 1 when confirmed
constexpr uint32_t kChooseStep = 0x0C08035C;           // team_select_choose_step(record)
constexpr uint32_t kGridStep = 0x0C08104E;             // the team grid step(record): draws the grid
constexpr uint32_t kShuffleTeams = 0x0C07FAB4;         // match_shuffle_table_37(record)
constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kButton2Free = 0x0C115842;          // input_button_2_free(side)
constexpr uint32_t kButton4Free = 0x0C1157E0;          // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_command_2(sound)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kModeRecordPointer = 0x0C2DA628;    // word: mode record; s8 +2

// Match context.
constexpr uint32_t kContextMatch = 12;                 // word: match record; its s8 +10 is the side
constexpr uint32_t kMatchSide = 10;
constexpr uint32_t kContextClock = 52;                 // word: clock record; s16 +8 is the game state
constexpr uint32_t kClockState = 8;
constexpr uint32_t kContextPressed = 68;               // word: buttons pressed this frame, 16 bits per port

// Fields of the screen record.
constexpr uint32_t kState = 0;                         // s8: the screen state below
constexpr uint32_t kEntrants = 1;                      // s8: number of entrants
constexpr uint32_t kFirstRandom = 2;                   // s8: first entrant that gets a random team
constexpr uint32_t kChooser = 3;                       // s8: the entrant choosing
constexpr uint32_t kCleared4 = 4, kCleared5 = 5;       // bytes cleared when the choosing state is entered or left
constexpr uint32_t kTransition = 13;                   // s8: frames of the current transition
constexpr uint32_t kCells = 6064;                      // {s8 mark, s8 team} per entrant
constexpr uint32_t kShuffled = 6142;                   // s8 per position: a team index
constexpr uint32_t kTaken = 6238;                      // byte per team: 1 when taken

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

// r8..r13, fr12..fr15, pr and 8 bytes of locals.
constexpr uint32_t kFrameBytes = 52;

int32_t byte_at(uint32_t record, uint32_t offset) { return load<int8_t>(record + offset); }
uint32_t cell(uint32_t record, int32_t entrant) { return record + kCells + 2 * static_cast<uint32_t>(entrant); }
uint32_t taken_flag(uint32_t record, int32_t team) { return record + kTaken + static_cast<uint32_t>(team); }

void draw(uint32_t sprite, float x, float y, float sx, float sy, float z, float alpha) {
    call_game<void>(kDrawSpriteAlpha, sprite, x, y, sx, sy, z, alpha);
}

template <std::size_t N>
void draw_legend(const LegendSprite (&legend)[N]) {
    for (const LegendSprite& s : legend) draw(s.sprite, s.x, kLegendY, 1.0f, 1.0f, kLegendDepth, 1.0f);
}

void draw_fade(uint32_t record, float depth) {
    const float alpha = static_cast<float>(byte_at(record, kTransition)) / kFadeFrames;
    draw(kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight, depth, alpha);
}

// A button at `bit` of each port in the set (1 = port 0, 2 = port 1, 3 = both): port 1's bit is 16 higher.
uint32_t button_mask(uint32_t ports, uint32_t bit) { return (ports & 2) << (bit + 15) | (ports & 1) << bit; }

int16_t game_state(uint32_t context) { return load<int16_t>(load<uint32_t>(context + kContextClock) + kClockState); }

// The side whose controller drives the screen: the chooser in game state 5 (and 6 unless the mode record's +2 is
// 1), both ports (2) in state 8 and, when byte +2 is above 1, in every state but 7; else the match record's side.
int32_t controlling_side(uint32_t record, uint32_t context) {
    const int32_t side = load<int8_t>(load<uint32_t>(context + kContextMatch) + kMatchSide);
    const int16_t state = game_state(context);
    if (state == kGameState5 || (state == kGameState6 && load<int8_t>(load<uint32_t>(kModeRecordPointer) + 2) != 1)) {
        return byte_at(record, kChooser);
    }
    if (byte_at(record, kFirstRandom) > 1) {
        if (game_state(context) != kGameState7) return kSharedSide;
    }
    if (game_state(context) == kGameState8) return kSharedSide;
    return side;
}

// The previous entrant chooses again: his team is given back (with team 38 for a team 39 cell) and his cell reset.
void give_back_last_choice(uint32_t record, uint32_t context) {
    store<uint8_t>(record + kChooser, static_cast<uint8_t>(byte_at(record, kChooser) - 1));
    store<uint8_t>(taken_flag(record, load<int8_t>(cell(record, byte_at(record, kChooser)) + 1)), 0);
    store<int8_t>(cell(record, byte_at(record, kChooser)), kMarkPlayer);
    if (load<int8_t>(cell(record, byte_at(record, kChooser)) + 1) == kTeamAlsoTaking38) {
        store<uint8_t>(record + kTaken + kTeam38, 0);
    }
    store<int8_t>(cell(record, byte_at(record, kChooser)) + 1, kNoTeam);
    if (game_state(context) == kGameState5 && byte_at(record, kChooser) == 1) {
        // In game state 5 the first entrant's team stays taken.
        store<uint8_t>(taken_flag(record, load<int8_t>(cell(record, 0) + 1)), 1);
    }
}

// Backs out of the confirmation into the choosing state.
void undo_last_choice(uint32_t record, uint32_t context) {
    give_back_last_choice(record, context);
    store<int8_t>(record + kState, kChoosing);
    store<int8_t>(record + kTransition, kChooseTransition);
    call_game<void>(kPlaySound, kSoundBack);
}

// The confirmation dialog (states 4 = yes highlighted, 5 = no): fades in over five frames, moves the highlight with
// bit 4 / bit 5, backs out with button 2 (or button 4 on no) and confirms with button 4 on yes.
void confirm_step(uint32_t record, uint32_t context, int32_t side) {
    call_game<void>(kSideControllerClass, static_cast<uint32_t>(side));
    const int32_t frames = byte_at(record, kTransition);
    const float fadeIn = static_cast<float>(frames) / static_cast<float>(kFadeInFrames);
    if (!(frames >= kFadeInFrames)) {
        store<uint8_t>(record + kTransition, static_cast<uint8_t>(byte_at(record, kTransition) + 1));
    }
    draw_fade(record, kFadeInDepth);
    draw_legend(kShortLegend);
    const float shadowAlpha = fadeIn * kDialogAlpha;
    draw(kDialogShadow, 174.0f, 126.0f, 36.5f, 22.5f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, 176.0f, 128.0f, 36.0f, 22.0f, kDialogDepth, shadowAlpha);
    call_game<void>(kGridStep, record);

    const uint32_t ports = static_cast<uint32_t>(side + 1);
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, 4)) != 0 &&
        byte_at(record, kState) == kConfirmNo) {
        store<int8_t>(record + kState, kConfirmYes);
        call_game<void>(kPlaySound, kSoundMove);
    }
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, 5)) != 0 &&
        byte_at(record, kState) == kConfirmYes) {
        store<int8_t>(record + kState, kConfirmNo);
        call_game<void>(kPlaySound, kSoundMove);
    }
    const bool yes = byte_at(record, kState) == kConfirmYes;
    draw(yes ? 21611 : 21607, 248.0f, 160.0f, 1.0f, 1.0f, kLegendDepth, fadeIn);
    draw(yes ? 21606 : 21610, 264.0f, 240.0f, 1.0f, 1.0f, kLegendDepth, fadeIn);

    if (call_game<int32_t>(kButton2Free, static_cast<uint32_t>(side)) != 0 ||
        (call_game<int32_t>(kButton4Free, static_cast<uint32_t>(side)) != 0 && byte_at(record, kState) == kConfirmNo)) {
        undo_last_choice(record, context);
        return;
    }
    if (call_game<int32_t>(kButton4Free, static_cast<uint32_t>(side)) == 0) return;
    if (byte_at(record, kState) != kConfirmYes) return;
    call_game<void>(kPlaySound, kSoundConfirmA);
    call_game<void>(kPlaySound, kSoundConfirmB);
    store<int8_t>(record + kState, kLeaving);
}

// After the closing fade: every entrant from the chooser on (up to 16 in game state 2, else up to the entrant
// count) gets the next team of the shuffled list that is not taken (the search wraps modulo 39), and in game
// states 2 and 3 the entrants from +2 on are marked.
void fill_remaining_entrants(uint32_t record, uint32_t context) {
    int32_t last = byte_at(record, kEntrants);
    int32_t position = 0;
    call_game<void>(kShuffleTeams, record);
    if (game_state(context) == kGameState2) last = kState2Entrants;
    for (int32_t entrant = byte_at(record, kChooser); entrant < last; ++entrant) {
        while (load<uint8_t>(taken_flag(record, load<int8_t>(record + kShuffled + static_cast<uint32_t>(position)))) !=
               0) {
            position = game_mod(position + 1, kTeamCount);
        }
        const uint32_t team = record + kShuffled + static_cast<uint32_t>(position);
        store<int8_t>(cell(record, entrant) + 1, load<int8_t>(team));
        store<int8_t>(cell(record, entrant), kMarkPlayer);
        store<uint8_t>(taken_flag(record, load<int8_t>(team)), 1);
    }
    const int16_t state = game_state(context);
    if (state == kGameState3 || state == kGameState2) {
        for (int32_t entrant = byte_at(record, kFirstRandom); entrant < byte_at(record, kEntrants); ++entrant) {
            store<int8_t>(cell(record, entrant), kMarkPlayer);
        }
    }
}

}  // namespace

// team_select_screen_step @0C08099C(record): returns 1 when the screen is over (state 7, or the end of state 6),
// else 0. States: 0 runs the entry step until it reports done (then 1) and the grid; 1 opens over 12 frames (then
// 3, clearing bytes +4/+5); 2 closes back to 0; 3 runs the choosing step and draws the long legend while the chooser
// is from +2 up to below the entrant count in game states 2 and 3 (or is entrant 1 in game state 7), else the short
// one;
// 4 and 5 are the confirmation dialog; 6 fades out over 24 frames and fills the remaining entrants.
int32_t team_select_screen_step(uint32_t record, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    const int32_t side = controlling_side(record, ctx);

    switch (byte_at(record, kState)) {
        case kEntering:
            if (call_game<int32_t>(kEnterStep, record) != 0) store<int8_t>(record + kState, kOpening);
            call_game<void>(kGridStep, record);
            draw_legend(kShortLegend);
            return 0;
        case kOpening: {
            call_game<void>(kEnterStep, record);
            call_game<void>(kGridStep, record);
            const int8_t frames = static_cast<int8_t>(byte_at(record, kTransition) + 1);
            store<int8_t>(record + kTransition, frames);
            if (!(frames > kOpenFrames)) return 0;
            store<int8_t>(record + kState, kChoosing);
            store<uint8_t>(record + kCleared4, 0);
            store<uint8_t>(record + kCleared5, 0);
            return 0;
        }
        case kClosing: {
            call_game<void>(kEnterStep, record);
            call_game<void>(kGridStep, record);
            const int8_t frames = static_cast<int8_t>(byte_at(record, kTransition) - 1);
            store<int8_t>(record + kTransition, frames);
            if (frames >= 1) return 0;
            store<int8_t>(record + kState, kEntering);
            store<uint8_t>(record + kCleared4, 0);
            store<uint8_t>(record + kCleared5, 0);
            return 0;
        }
        case kChoosing: {
            call_game<void>(kChooseStep, record);
            const int16_t state = game_state(ctx);
            bool longLegend = false;
            if ((state == kGameState3 || state == kGameState2) &&
                !(byte_at(record, kFirstRandom) > byte_at(record, kChooser)) &&
                !(byte_at(record, kChooser) >= byte_at(record, kEntrants))) {
                longLegend = true;
            } else if (state == kGameState7 && byte_at(record, kChooser) == 1) {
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
            call_game<void>(kGridStep, record);
            if (!(byte_at(record, kTransition) >= kLeaveFrames)) {
                store<uint8_t>(record + kTransition, static_cast<uint8_t>(byte_at(record, kTransition) + 1));
                return 0;
            }
            fill_remaining_entrants(record, ctx);
            return 1;
        default: return 1;
    }
}

namespace {

constexpr uint32_t kPadPortGet = 0x0C1233B4;           // pad_port_get(port): the port's record, word -2 when empty
constexpr uint32_t kSpriteLayerAlloc = 0x0C122798;     // sprite_layer_alloc(layer, x, y, sprite)
constexpr uint32_t kDrawNumber = 0x0C081B8A;           // hud_draw_number_alpha(x, y, value, alternate, alpha)
constexpr uint32_t kRepeatCounter = 0x0C345FA4;        // s8: frames a direction has been held
constexpr uint32_t kContextHeld = 60;                  // word: buttons held, 16 bits per port
constexpr uint32_t kClockFrames = 44;                  // clock record word: frame counter

// Fields of the screen record used by the set-up page.
constexpr uint32_t kSetupRow = 5;                      // s8: 0 = entrant count row, 1 = player count row
constexpr uint32_t kEnabledTeams = 16;                 // s8: number of teams enabled (the count limit in state 3)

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

// r8..r13, fr12..fr15, pr, macl and 24 bytes of locals.
constexpr uint32_t kSetupFrameBytes = 72;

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

void set_byte(uint32_t record, uint32_t offset, int32_t value) {
    store<uint8_t>(record + offset, static_cast<uint8_t>(value));
}

// The cursor buttons of the set-up page. The player count row (or game state 1) moves the number of players
// between 1 and the entrant count (2 only with both pads in); in game state 3 the entrant count moves by one
// between 3 (and above the player count) and the number of enabled teams; otherwise it steps between 4, 8 and 16.
void setup_input(uint32_t record, uint32_t context, uint32_t ports, bool bothPads) {
    const auto cursor = [&] { call_game<void>(kPlaySound, kSoundCursor); };
    if (byte_at(record, kSetupRow) == 1 || game_state(context) == kGameState1) {
        if (move_requested(context, ports, kButtonRight) &&
            !(byte_at(record, kFirstRandom) >= byte_at(record, kEntrants)) && bothPads) {
            set_byte(record, kFirstRandom, byte_at(record, kFirstRandom) + 1);
            cursor();
        }
        if (move_requested(context, ports, kButtonLeft) && byte_at(record, kFirstRandom) > 1) {
            set_byte(record, kFirstRandom, byte_at(record, kFirstRandom) - 1);
            cursor();
        }
    } else if (game_state(context) == kGameState3) {
        if (move_requested(context, ports, kButtonRight) &&
            !(byte_at(record, kEntrants) >= byte_at(record, kEnabledTeams))) {
            set_byte(record, kEntrants, byte_at(record, kEntrants) + 1);
            cursor();
        }
        if (move_requested(context, ports, kButtonLeft) && byte_at(record, kEntrants) > kMinEntrants &&
            byte_at(record, kEntrants) > byte_at(record, kFirstRandom)) {
            set_byte(record, kEntrants, byte_at(record, kEntrants) - 1);
            cursor();
        }
    } else {
        if (move_requested(context, ports, kButtonRight)) {
            const int32_t entrants = byte_at(record, kEntrants);
            if (!(entrants >= kMediumField)) {
                set_byte(record, kEntrants, kMediumField);
                cursor();
            } else if (!(entrants >= kLargeField)) {
                set_byte(record, kEntrants, kLargeField);
                cursor();
            }
        }
        if (move_requested(context, ports, kButtonLeft)) {
            if (byte_at(record, kEntrants) > kMediumField && !(byte_at(record, kFirstRandom) > kMediumField)) {
                set_byte(record, kEntrants, kMediumField);
                cursor();
            } else if (byte_at(record, kEntrants) > kSmallField && !(byte_at(record, kFirstRandom) > kSmallField)) {
                set_byte(record, kEntrants, kSmallField);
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
    call_game<void>(kDrawNumber, kNumberColumn, row, static_cast<uint32_t>(byte_at(record, offset)), 0u, alpha);
}

// The two rows of game states 2 and 3: the entrant count and the player count, the selected row at full alpha.
void draw_count_rows(uint32_t record, uint32_t context, float fade, bool bothPads) {
    if (byte_at(record, kSetupRow) == 0) {
        if (game_state(context) == kGameState3) {
            if (byte_at(record, kEntrants) > kMinEntrants &&
                byte_at(record, kEntrants) > byte_at(record, kFirstRandom)) {
                draw_arrow(context, kArrowLeft, kArrowLeftX, kCountRowY, fade);
            }
            if (!(byte_at(record, kEntrants) >= byte_at(record, kEnabledTeams))) {
                draw_arrow(context, kArrowRight, kArrowRightX, kCountRowY, fade);
            }
        } else {
            const int32_t entrants = byte_at(record, kEntrants);
            if (entrants > kSmallField && !(byte_at(record, kFirstRandom) > entrants / 2)) {
                draw_arrow(context, kArrowLeft, kArrowLeftX, kCountRowY, fade);
            }
            if (!(byte_at(record, kEntrants) >= kLargeField)) {
                draw_arrow(context, kArrowRight, kArrowRightX, kCountRowY, fade);
            }
        }
        const float dimmed = fade * kDimmed;
        draw_number(kCountNumberRow, record, kEntrants, fade);
        draw_number(kPlayersNumberRow, record, kFirstRandom, dimmed);
        draw(kCountLabel, 216.0f, 152.0f, 1.0f, 1.0f, kLegendDepth, fade);
        draw(kPlayersLabel, 208.0f, 224.0f, 1.0f, 1.0f, kLegendDepth, dimmed);
        return;
    }
    if (byte_at(record, kFirstRandom) > 1) draw_arrow(context, kArrowLeft, kArrowLeftX, kPlayersRowY, fade);
    if (!(byte_at(record, kFirstRandom) >= byte_at(record, kEntrants)) && bothPads) {
        draw_arrow(context, kArrowRight, kArrowRightX, kPlayersRowY, fade);
    }
    const float dimmed = fade * kDimmed;
    draw_number(kCountNumberRow, record, kEntrants, dimmed);
    draw_number(kPlayersNumberRow, record, kFirstRandom, fade);
    draw(kCountLabel, 216.0f, 152.0f, 1.0f, 1.0f, kLegendDepth, dimmed);
    draw(kPlayersLabel, 208.0f, 224.0f, 1.0f, 1.0f, kLegendDepth, fade);
}

// The single row of the other game states: the player count, with its label as a layer sprite.
void draw_players_row(uint32_t record, uint32_t context, float fade, bool bothPads) {
    call_game<void>(kSpriteLayerAlloc, 1u, 26u, 19u, kPlayersLabel);
    if (byte_at(record, kFirstRandom) > 1) draw_arrow(context, kArrowLeft, kArrowLeftX, kPlayersOnlyRowY, fade);
    if (!(byte_at(record, kFirstRandom) >= byte_at(record, kEntrants)) && bothPads) {
        draw_arrow(context, kArrowRight, kArrowRightX, kPlayersOnlyRowY, fade);
    }
    draw_number(kPlayersOnlyNumberRow, record, kFirstRandom, fade);
    if (game_state(context) == kGameState1) set_byte(record, kEntrants, kState1Entrants);
}

}  // namespace

// team_select_setup_step @0C07FB38(record): the set-up page in front of the team selection, where the number of
// entrants and of players are chosen. Returns 1 when button 4 confirms (with two sounds), else 0; button 2 sets the
// screen state to 7 (leave). The page fades with the transition counter +13 (alpha (12 - frames) / 12) and takes
// input only while the counter is 0; the player count falls back to 1 unless both pads are plugged in. In game
// states 2 and 3 up / down (bits 4 / 5) switch between the entrant count row and the player count row.
int32_t team_select_setup_step(uint32_t record, ContextPointer context) {
    const GuestFrame frame(kSetupFrameBytes);
    const uint32_t ctx = context.address;
    const int32_t side = load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide);
    const float fade =
        static_cast<float>(kSetupFadeFrames - byte_at(record, kTransition)) / static_cast<float>(kSetupFadeFrames);
    const uint32_t port0 = call_game<uint32_t>(kPadPortGet, 0u);
    const uint32_t port1 = call_game<uint32_t>(kPadPortGet, 1u);
    const bool bothPads = load<int32_t>(port0) != kNoPad && load<int32_t>(port1) != kNoPad;
    call_game<void>(kSideControllerClass, static_cast<uint32_t>(side));

    const float shadowAlpha = fade * kShadowAlpha;
    draw(kDialogShadow, 174.0f, 126.0f, 36.5f, 22.5f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, 176.0f, 128.0f, 36.0f, 22.0f, kDialogDepth, shadowAlpha);
    draw(kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight, kFadeInDepth, fade * kBackdropAlpha);

    const uint32_t ports = static_cast<uint32_t>(side + 1);
    update_repeat_counter(ctx, ports);
    if (byte_at(record, kTransition) == 0) setup_input(record, ctx, ports, bothPads);
    if (!bothPads) set_byte(record, kFirstRandom, 1);

    const int16_t state = game_state(ctx);
    if (state == kGameState3 || state == kGameState2) {
        if (byte_at(record, kTransition) == 0) {
            const uint32_t pressed = load<uint32_t>(ctx + kContextPressed);
            if ((pressed & button_mask(ports, kButtonUp)) != 0 || (pressed & button_mask(ports, kButtonDown)) != 0) {
                set_byte(record, kSetupRow, (byte_at(record, kSetupRow) + 1) % 2);
                call_game<void>(kPlaySound, kSoundCursor);
            }
        }
        draw_count_rows(record, ctx, fade, bothPads);
    } else {
        draw_players_row(record, ctx, fade, bothPads);
    }

    if (byte_at(record, kTransition) != 0) return 0;
    if (call_game<int32_t>(kButton4Free, static_cast<uint32_t>(side)) != 0) {
        call_game<void>(kPlaySound, kSoundConfirmB);
        call_game<void>(kPlaySound, kSoundConfirmA);
        return 1;
    }
    if (call_game<int32_t>(kButton2Free, static_cast<uint32_t>(side)) != 0) {
        store<int8_t>(record + kState, kDone);
        call_game<void>(kPlaySound, kSoundBack);
    }
    return 0;
}

namespace {

constexpr uint32_t kGroupLists = 0x0C25ABDC;          // per group, 11 bytes: s8 team count, then s8 team per item
constexpr uint32_t kGroupListBytes = 11;
constexpr uint32_t kCursorGroup = 4, kCursorItem = 5;  // s8: the cursor in the team grid
constexpr uint32_t kHiddenTeamNote = 8;                // byte: 39 once the hidden team was chosen
constexpr uint32_t kGroupCount = 15;                   // s8: number of groups shown
constexpr uint32_t kButtonStart = 10;
constexpr uint32_t kSoundGroup = 293, kSoundItem = 292, kSoundRefused = 291;
constexpr int8_t kHiddenBaseTeam = 38, kHiddenTeam = 39;
constexpr int32_t kSkipTakenSteps = 40;
// The hidden team: team 38 chosen with button 4 pressed while bit 3 is held and none of 0x703, on either port.
constexpr uint32_t kHiddenPress0 = 4, kHiddenBlock0 = 1795, kHiddenHold0 = 8;
constexpr uint32_t kHiddenPress1 = 0x00040000, kHiddenBlock1 = 0x07030000, kHiddenHold1 = 0x00080000;

// r8..r13, pr, macl and 8 bytes of locals.
constexpr uint32_t kChooseFrameBytes = 40;

uint32_t group_list(uint32_t record) {
    return kGroupLists + kGroupListBytes * static_cast<uint32_t>(byte_at(record, kCursorGroup));
}
int32_t group_size(uint32_t record) { return load<int8_t>(group_list(record)); }
int32_t cursor_team(uint32_t record) {
    return load<int8_t>(group_list(record) + 1 + static_cast<uint32_t>(byte_at(record, kCursorItem)));
}

// Whether the chooser still has a choice to make: below the first random entrant (or in game states 2 and 3) and
// below the entrant count.
bool chooser_left(uint32_t record, uint32_t context) {
    const int32_t chooser = byte_at(record, kChooser);
    if (chooser >= byte_at(record, kFirstRandom) && game_state(context) != kGameState3 &&
        game_state(context) != kGameState2) {
        return false;
    }
    return !(chooser >= byte_at(record, kEntrants));
}

// Ends the choosing: the confirmation dialog, highlight on yes, fading in from frame 0.
void open_confirmation(uint32_t record) {
    store<int8_t>(record + kState, kConfirmYes);
    store<uint8_t>(record + kTransition, 0);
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
    for (int32_t entrant = 0; entrant < byte_at(record, kChooser); ++entrant) {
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
        if (game_state(context) == kGameState7 && byte_at(record, kChooser) == 1) {
            store<int8_t>(cell(record, byte_at(record, kChooser)), kMarkPlayer);
        } else {
            const int32_t chooser = byte_at(record, kChooser);
            set_byte(cell(record, chooser), 0, chooser);
        }
    };
    if (hidden_team_code(context) && cursor_team(record) == kHiddenBaseTeam) {
        store<int8_t>(cell(record, byte_at(record, kChooser)) + 1, kHiddenTeam);
        set_mark();
        store<uint8_t>(taken_flag(record, cursor_team(record)), 1);
        store<uint8_t>(taken_flag(record, kHiddenTeam), 1);
        store<int8_t>(record + kHiddenTeamNote, kHiddenTeam);
    } else {
        const uint32_t entry = cell(record, byte_at(record, kChooser));
        store<int8_t>(entry + 1, static_cast<int8_t>(cursor_team(record)));
        set_mark();
        store<uint8_t>(taken_flag(record, cursor_team(record)), 1);
    }
    set_byte(record, kChooser, byte_at(record, kChooser) + 1);
}

// Moves the cursor past taken teams: 40 steps, each moving to the next item (and group) while the team under the
// cursor is taken.
void skip_taken_teams(uint32_t record) {
    for (int32_t step = kSkipTakenSteps; step != 0; --step) {
        if (load<int8_t>(taken_flag(record, cursor_team(record))) != 1) continue;
        set_byte(record, kCursorItem, byte_at(record, kCursorItem) + 1);
        if (byte_at(record, kCursorItem) >= group_size(record)) {
            set_byte(record, kCursorItem, 0);
            set_byte(record, kCursorGroup, game_mod(byte_at(record, kCursorGroup) + 1, byte_at(record, kGroupCount)));
        }
    }
}

void choose_input(uint32_t record, uint32_t context) {
    const GuestFrame frame(kChooseFrameBytes);
    const int32_t side = controlling_side(record, context);
    call_game<void>(kSideControllerClass, static_cast<uint32_t>(side));
    const uint32_t ports = static_cast<uint32_t>(side + 1);
    update_repeat_counter(context, ports);
    if (!chooser_left(record, context)) {
        open_confirmation(record);
        return;
    }

    if (move_requested(context, ports, kButtonLeft)) {
        const int32_t groups = byte_at(record, kGroupCount);
        set_byte(record, kCursorGroup, game_mod(byte_at(record, kCursorGroup) + groups - 1, groups));
        set_byte(record, kCursorItem, 0);
        call_game<void>(kPlaySound, kSoundGroup);
    }
    if (move_requested(context, ports, kButtonRight)) {
        set_byte(record, kCursorGroup, game_mod(byte_at(record, kCursorGroup) + 1, byte_at(record, kGroupCount)));
        set_byte(record, kCursorItem, 0);
        call_game<void>(kPlaySound, kSoundGroup);
    }
    if (move_requested(context, ports, kButtonUp)) {
        const int32_t items = group_size(record);
        set_byte(record, kCursorItem, game_mod(byte_at(record, kCursorItem) + items - 1, items));
        call_game<void>(kPlaySound, kSoundItem);
    }
    if (move_requested(context, ports, kButtonDown)) {
        set_byte(record, kCursorItem, game_mod(byte_at(record, kCursorItem) + 1, group_size(record)));
        call_game<void>(kPlaySound, kSoundItem);
    }
    // Start ends the choosing once the players have chosen (in game states 2 and 3), or for entrant 1 in state 7.
    if ((load<uint32_t>(context + kContextPressed) & button_mask(ports, kButtonStart)) != 0) {
        const bool inState2Or3 = game_state(context) == kGameState3 || game_state(context) == kGameState2;
        if ((inState2Or3 && byte_at(record, kChooser) >= byte_at(record, kFirstRandom)) ||
            (game_state(context) == kGameState7 && byte_at(record, kChooser) == 1)) {
            call_game<void>(kPlaySound, kSoundConfirmA);
            call_game<void>(kPlaySound, kSoundConfirmB);
            open_confirmation(record);
            return;
        }
    }
    if (call_game<int32_t>(kButton2Free, static_cast<uint32_t>(side)) != 0) {
        if (byte_at(record, kChooser) > 0) {
            give_back_last_choice(record, context);
        } else if (game_state(context) == kGameState3 || game_state(context) == kGameState1 ||
                   game_state(context) == kGameState2) {
            set_byte(record, kCursorGroup, 0);
            set_byte(record, kCursorItem, 0);
            store<int8_t>(record + kState, kClosing);
        } else {
            store<int8_t>(record + kState, kDone);
        }
        call_game<void>(kPlaySound, kSoundBack);
        return;
    }
    if (call_game<int32_t>(kButton4Free, static_cast<uint32_t>(side)) == 0) return;
    if (cursor_team_free(record, context)) {
        call_game<void>(kPlaySound, kSoundConfirmA);
        call_game<void>(kPlaySound, kSoundConfirmB);
        take_cursor_team(record, context);
        if (chooser_left(record, context)) skip_taken_teams(record);
    } else {
        call_game<void>(kPlaySound, kSoundRefused);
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
    tail_call_game<void>(kGridStep, record);
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C07FB38, team_select_setup_step, game::competition::team_select_setup_step)
VS2_GAME_FUNCTION(0x0C08035C, team_select_choose_step, game::competition::team_select_choose_step)
VS2_GAME_FUNCTION(0x0C08099C, team_select_screen_step, game::competition::team_select_screen_step)