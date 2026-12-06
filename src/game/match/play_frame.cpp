// The in-play frame step of a match: possession checks, the timers kept while
// the ball is in play, a ball that stays too long out at one end, the match
// event (goal, ball out of play, foul ...) and its timer, and the end-of-play
// checks (golden goal, play situation) that change the match phase.
//
// The match event word at 0C2E4720 is 0 while the ball is in play; a goal sets
// it to 10, the ball going out to 3, 4, 5 or 11 by how it went out, a pending
// decision to 6. Its timer (0C2E4724) counts the event down; when it runs out
// the event becomes the next match phase.
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <string>
#include <cstdlib>
#include <cstdio>

#include "abi.h"
#include "cheats.h"
#include "dc.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2 { void input_journal_keep(const std::string& tag); }

namespace vs2::game::match {
namespace {

// Game functions called from here.
constexpr uint32_t kBallEntrySideCode = 0x0C0AD9C8;  // ball_entry_side_code(a, b, c): 2 when it holds
constexpr uint32_t kRingLaunch = 0x0C070FA8;         // match_ring_launch(ring, a, direction, b, x, y, z)
constexpr uint32_t kSetPhase = 0x0C0BD8FA;           // match_set_play_phase(phase)
constexpr uint32_t kClearPlayerCard = 0x0C0EAA64;    // hud_clear_player_card()
constexpr uint32_t kCheckGoldenGoal = 0x0C0C7CC0;    // match_check_golden_goal(): 0 ends the checks
constexpr uint32_t kCheckSituation = 0x0C0C7E40;     // match_check_play_situation(): 0 ends the checks
constexpr uint32_t kActionCode1 = 0x0C0BF41C;        // match_call_action_code_1()
constexpr uint32_t kModeAllowedBits = 0x0C113202;    // player_mode_allowed_bits(bits)
constexpr uint32_t kModeSettingC = 0x0C1131AE;       // match_mode_setting_column2(): byte
constexpr uint32_t kCheckOutOfPlay = 0x0C07321C;     // match_check_ball_out_of_play(ring)
constexpr uint32_t kIncTeamCounter = 0x0C0ABD48;     // match_inc_team_counter(side)
constexpr uint32_t kDrawTeamScores = 0x0C0AD314;     // hud_draw_team_scores()
constexpr uint32_t kPlayEffectB = 0x0C116052;        // snd_play_se_command_3(effect)
constexpr uint32_t kBankRequestCued = 0x0C115EF2;    // snd_bank_request_cued(sound)
constexpr uint32_t kSwapTeamLeader = 0x0C0AD224;     // match_swap_team_leader()
constexpr uint32_t kRecordGoalTime = 0x0C0E85A4;     // team_stat_record_goal_time(side)
constexpr uint32_t kAddScoreSituation = 0x0C0944D0;  // match_add_score_situation(side)
constexpr uint32_t kPlayEffect = 0x0C11603E;         // snd_play_se_command_2(effect)
constexpr uint32_t kStartStateClip = 0x0C0E0234;     // player_start_state_clip(player)
constexpr uint32_t kLateLeadCheck = 0x0C0BEE80;      // match_late_lead_check()
constexpr uint32_t kDisplayStateStep = 0x0C093C18;   // hud_display_state_step(display)

// Match globals.
constexpr uint32_t kMatchEvent = 0x0C2E4720;         // u32: 0 in play, else the event
constexpr uint32_t kEventTimer = 0x0C2E4724;         // u32
constexpr uint32_t kEventFrames = 0x0C2E4728;        // u32: frames since the event
constexpr uint32_t kAttackLatch = 0x0C29E16E;        // u8: cleared on a goal or a long attack
constexpr uint32_t kPossessionFrames = 0x0C19309C;   // u32
constexpr uint32_t kPossessionHolder = 0x0C25B786;   // s8: player number of the first possession frame
constexpr uint32_t kAttackFrames = 0x0C1930A0;       // u32
constexpr uint32_t kAttackSignal = 0x0C1930A4;       // u32
constexpr uint32_t kDecisionCounts = 0x0C2E65B4;     // 3 bytes per team code
constexpr uint32_t kRequestFlag = 0x0C25B77C;        // u32
constexpr uint32_t kModeFrames = 0x0C17B66C;         // u32 per mode setting
constexpr uint32_t kRecordsLeft = 0x0C29EC69;        // u8
constexpr uint32_t kGoalEffects = 0x0C139FD4;        // word per goal cue: crowd effect
constexpr uint32_t kGoalSounds = 0x0C139FC0;         // word per goal cue: cued sound

// Match controller fields.
constexpr uint32_t kRingRecord = 0x04;
constexpr uint32_t kModeRecord = 0x08;
constexpr uint32_t kMatchRecordField = 0x0C;
constexpr uint32_t kSignalRecord = 0x10;             // words +8 and +116
constexpr uint32_t kSceneRecord = 0x18;              // floats +36/+40: the decision point
constexpr uint32_t kDisplayRecord = 0x24;
constexpr uint32_t kMatchStateRecord = 0x34;
constexpr uint32_t kSideClipA = 0x54, kSideClipB = 0x58;   // pointers to the player clipped on a restart
constexpr uint32_t kPlayers = 0xC4;

// Ring record fields (the ball's touch history).
constexpr uint32_t kRingCurrent = 14488;             // word: current entry, float +16 the ball's z
constexpr uint32_t kRingToucher = 14504;             // word: player of the last touch
constexpr uint32_t kRingPreviousToucher = 14508;
constexpr uint32_t kRingPasser = 14512;
constexpr uint32_t kRingOwner = 14516;
constexpr uint32_t kRingPassMark = 14704;            // word: -2 when unset
constexpr uint32_t kRingOutY = 14724, kRingOutX = 14728;   // floats
constexpr uint32_t kRingOutKind = 14748;
constexpr uint32_t kRingGoalSide = 14752;            // word: -2 no goal, else the scoring side
constexpr uint32_t kRingOutSide = 14756;             // word: -2 in play
constexpr uint32_t kRingSideRecord = 15496;          // word: record whose byte +19 is tested
constexpr uint32_t kRingEndFrames = 15508;           // word: frames the ball spent at one end

// Mode record (+0x08) fields.
constexpr uint32_t kModeTeamSide = 44, kModeTeam = 48;
constexpr uint32_t kModeDecision = 108, kModePlay = 112, kModeHolder = 116, kModeHolderB = 117;
constexpr uint32_t kModeDecisionTeam = 120, kModeDecisionA = 124, kModeDecisionB = 128, kModeDecisionTime = 132;
constexpr uint32_t kModeScorer = 176, kModeScorerSide = 180;

// Player record fields.
constexpr uint32_t kPlayerNumber = 12, kPlayerTeam = 14;   // s8
constexpr uint32_t kPlayerCelebration = 83;          // s8: bit 7 picks the crowd effect over the cued sound
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

constexpr int32_t kNone = -2;
constexpr int32_t kPlayersPerTeam = 11;

uint32_t player_record(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayers + 4 * index);
}

}  // namespace

// match_play_phase_frame_step: one frame of play. See the top of the file;
// the steps in order:
//   * the match state's frame count (+40) goes up;
//   * possession (play word +112 of the mode record not 2 or 3): over 25
//     frames with the same holder a decision is taken - unless the ball's
//     entry side code says 2 (play word 2) - recording the holder's team and
//     bytes and 90 frames (play word 3) and counting it for the team; before
//     that a holder from the other team, or a different player than the last
//     toucher and the first frame's holder, ends the count (play word 2);
//   * while the ball is in play, the attack timer counts up while the latch
//     is set (else both timers clear), the signal follows the +0x10 record's
//     word +8, and the timer is reset (and the latch cleared) past 80 frames
//     without a signal or past 300;
//   * a ball beyond 34.2 at one end for more than 100 frames is launched
//     back (towards the far side of its z);
//   * an event counts its timer down; at zero, the clock (half +52 or +56 by
//     the match record's byte +9) gets 30 frames (60 for a goal), the event
//     becomes the phase and is cleared; non-goal events count frames;
//   * otherwise the golden goal and play situation checks pick phase 20 or
//     14, the ball is checked for leaving the field, and a goal or the ball
//     out of play starts its event.
// It ends with the HUD's display state step.
void play_phase_frame_step(ContextPointer context) {
    if (const int frames = g_cheatClockPending.exchange(0); frames > 0) {   // F10: take time off the match clock
        constexpr uint32_t kRemaining = 48;   // s32 in the match state: frames left, counts down from 7200
        const uint32_t clock = load<uint32_t>(context.address + 0x34) + kRemaining;
        store<int32_t>(clock, std::max<int32_t>(1, load<int32_t>(clock) - frames));
    }

    constexpr uint32_t kFrameBytes = 44;             // six saved registers, three float registers, pr, a local
    constexpr uint32_t kStateFrames = 40, kStateClockA = 52, kStateClockB = 56, kStateRequest = 84;
    constexpr uint32_t kStatePhase = 4;              // s16
    constexpr int32_t kDecisionFrames = 25, kDecisionTime = 90;
    constexpr int32_t kPlayKeep = 2, kPlayDecided = 3;
    constexpr int32_t kAttackNoSignalLimit = 80, kAttackLimit = 300;
    constexpr float kEndDistance = 0x1.119998p+5f;   // 34.1999969
    constexpr int32_t kEndFramesLimit = 100;
    constexpr uint32_t kLaunchAway = 32768, kLaunchSpeed = 5376;
    constexpr float kLaunchX = 3.0f, kLaunchY = 0.0f, kLaunchZ = 0x1.333332p-2f;   // 0.299999982
    constexpr int32_t kEventGoal = 10, kEventOut = 3, kEventOutKind2 = 4, kEventOutKind3 = 5;
    constexpr int32_t kEventOutLatched = 11, kEventDecision = 6;
    constexpr int32_t kGoalClock = 60, kEventClock = 30;
    constexpr uint32_t kMatchRecordHalf = 9;
    constexpr uint8_t kSecondHalf = 2;
    constexpr int32_t kPhaseEnd = 20, kPhasePlay = 14;
    constexpr uint32_t kGoalEventTime = 10, kOutEventTime = 30;
    constexpr uint32_t kMatchScoreByte = 0x12;       // u8 of the side's slot record, kept below 99
    constexpr uint8_t kMaxScore = 99;
    constexpr float kOutX = 0x1.0570a2p+2f;          // 4.08499956
    constexpr float kOutY = 0x1.6eb850p+1f;          // 2.86499977
    constexpr uint32_t kOutEffect = 306, kDecisionEffect = 307;
    // Goal cues, indices into the two sound tables.
    constexpr uint32_t kCueDefault = 0, kCueMatched = 1, kCueBehind = 2, kCueOwnGoal = 3, kCueSignal = 4;

    const auto ring = [&] { return load<uint32_t>(context.address + kRingRecord); };

    {   // VS2_BALL_JUMP=1: report a ball that moves implausibly far in one frame (a development aid; read-only)
        static const bool watch = getenv("VS2_BALL_JUMP") != nullptr;
        if (watch) {
            static float lastX, lastZ;
            static uint32_t lastEntry = 0;
            static BallWatch prevNotes;
            constexpr uint32_t kSampleArray = 0x98, kSampleWatchBytes = 0xA8;   // ring + 0x98: samples 0..5 (28 bytes each)
            static bool have = false;
            const uint32_t entry = load<uint32_t>(ring() + kRingCurrent);
            const float x = load<float>(entry + 8), z = load<float>(entry + 16);
            const uint32_t st = load<uint32_t>(context.address + 0x34);
            if (have && std::fabs(x - lastX) + std::fabs(z - lastZ) > 4.0f) {
                if (FILE* f = std::fopen((std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share/vs2-native/ball_jumps.txt").c_str(), "a")) {
                    std::fprintf(f, "frame %llu ball (%.2f, %.2f) -> (%.2f, %.2f) phase %d event_frames %d clock %d request %d pr %08x\n",
                                 (unsigned long long)g_frames, lastX, lastZ, x, z, (int)load<int16_t>(st + 4), load<int32_t>(st + 40),
                                 load<int32_t>(st + 48), load<int32_t>(st + 84), g_cpu.pr);
                    const uint32_t previous = load<uint32_t>(ring() + kRingCurrent + 4);
                    std::fprintf(f, "  entry %08x (last frame %08x) previous-pointer %08x\n", entry, lastEntry, previous);
                    for (const uint32_t e : {lastEntry, entry, previous}) {
                        std::fprintf(f, "  @%08x:", e);
                        for (uint32_t o = 0; o < 48; o += 4) std::fprintf(f, " %.2f", load<float>(e + o));
                        std::fprintf(f, "\n");
                    }
                    for (const auto* notes : {&prevNotes, &g_ballWatch}) {
                        std::fprintf(f, "  %s frame, rewrites that changed the samples (%u, %u more):",
                                     notes == &prevNotes ? "previous" : "this", notes->count, notes->dropped);
                        for (uint32_t i = 0; i < notes->count; ++i)
                            std::fprintf(f, " %s+%u(pr %08x)", notes->notes[i].name, notes->notes[i].offset, notes->notes[i].pr);
                        std::fprintf(f, "\n");
                    }
                    std::fclose(f);
                }
                // A set piece (corner, goal kick, throw-in, kick-off) starts with event_frames 0; a jump that comes
                // with a running count is a teleport: keep the RAM of that frame (at most three).
                static int dumped = 0;
                if (load<int32_t>(st + 40) != 0 && dumped < 3) {
                    ++dumped;
                    vs2::input_journal_keep("teleport_" + std::to_string((unsigned long long)g_frames));
                    const std::string name = std::string(getenv("HOME") ? getenv("HOME") : ".") +
                                             "/.local/share/vs2-native/ball_jump_" + std::to_string((unsigned long long)g_frames) + ".ram";
                    if (FILE* r = std::fopen(name.c_str(), "wb")) {
                        std::fwrite(g_ram, 1, kRamSize, r);
                        std::fclose(r);
                    }
                    if (FILE* f = std::fopen((std::string(getenv("HOME") ? getenv("HOME") : ".") + "/.local/share/vs2-native/ball_jumps.txt").c_str(), "a")) {
                        std::fprintf(f, "  TELEPORT: RAM kept in %s\n", name.c_str());
                        std::fclose(f);
                    }
                }
            }
            lastEntry = entry;
            // Watch the first samples (the ones set pieces and the held ball use) for the next frame's notes.
            prevNotes = g_ballWatch;
            g_ballWatch.count = g_ballWatch.dropped = 0;
            g_ballWatch.base = ring() + kSampleArray;
            g_ballWatch.size = kSampleWatchBytes;
            lastX = x; lastZ = z; have = true;
        }
    }
    const auto mode_record = [&] { return load<uint32_t>(context.address + kModeRecord); };
    const auto match_state = [&] { return load<uint32_t>(context.address + kMatchStateRecord); };
    const auto match_record = [&] { return load<uint32_t>(context.address + kMatchRecordField); };
    const auto event = [] { return load<int32_t>(kMatchEvent); };

    // The original keeps the launch's three floats in fr13..fr15 (saved on entry, restored before the last step)
    // for every call after a launch.
    const uint32_t savedFr13 = g_cpu.fr.u[13], savedFr14 = g_cpu.fr.u[14], savedFr15 = g_cpu.fr.u[15];
    {
        GuestFrame frame(kFrameBytes);
        const uint32_t state = match_state();
        store<uint32_t>(state + kStateFrames, load<uint32_t>(state + kStateFrames) + 1);

        // Possession.
        const uint32_t holderIndex = static_cast<uint32_t>(load<int8_t>(mode_record() + kModeHolder));
        const uint32_t holder = player_record(context, holderIndex);
        const int32_t play = load<int32_t>(mode_record() + kModePlay);
        if (play != kPlayKeep && play != kPlayDecided) {
            const int32_t frames = load<int32_t>(kPossessionFrames) + 1;
            store<int32_t>(kPossessionFrames, frames);
            if (frames > kDecisionFrames) {
                if (call_game<int32_t>(kBallEntrySideCode, 1u, 0u, 0u) == 2) {
                    store<int32_t>(mode_record() + kModePlay, kPlayKeep);
                } else {
                    store<int32_t>(mode_record() + kModePlay, kPlayDecided);
                    store<int32_t>(mode_record() + kModeDecision, 1);
                    store<int32_t>(mode_record() + kModeDecisionTeam, load<int8_t>(holder + kPlayerTeam));
                    store<int32_t>(mode_record() + kModeDecisionA, load<int8_t>(mode_record() + kModeHolder));
                    store<int32_t>(mode_record() + kModeDecisionB, load<int8_t>(mode_record() + kModeHolderB));
                    store<int32_t>(mode_record() + kModeDecisionTime, kDecisionTime);
                    const int32_t team = load<int8_t>(holder + kPlayerTeam);
                    const uint32_t count = kDecisionCounts + static_cast<uint32_t>(3 * team);
                    store<int8_t>(count, static_cast<int8_t>(load<int8_t>(count) + 1));
                }
                store<uint32_t>(kPossessionFrames, 0);
            } else {
                const uint32_t toucher = player_record(context, load<uint32_t>(ring() + kRingToucher));
                if (frames == 1) store<int8_t>(kPossessionHolder, load<int8_t>(ring() + kRingToucher));
                // Possession holds while the toucher is the holder's team-mate and is the holder or the
                // player who had the ball on the first frame.
                const int8_t number = load<int8_t>(toucher + kPlayerNumber);
                const bool sameTeam = load<int8_t>(holder + kPlayerTeam) == load<int8_t>(toucher + kPlayerTeam);
                const bool held = sameTeam && (number == load<int8_t>(holder + kPlayerNumber) ||
                                               number == load<int8_t>(kPossessionHolder));
                if (!held) {
                    store<int32_t>(mode_record() + kModePlay, kPlayKeep);
                    store<uint32_t>(kPossessionFrames, 0);
                }
            }
        }

        // The attack timer, while the ball is in play.
        if (event() == 0) {
            if (load<int8_t>(kAttackLatch) != 0) {
                store<int32_t>(kAttackFrames, load<int32_t>(kAttackFrames) + 1);
            } else {
                store<int32_t>(kAttackFrames, 0);
                store<int32_t>(kAttackSignal, 0);
            }
            const uint32_t signals = load<uint32_t>(context.address + kSignalRecord);
            if (load<int32_t>(signals + 8) != 0) store<int32_t>(kAttackSignal, load<int32_t>(signals + 8));
            if (load<int32_t>(kAttackFrames) > kAttackNoSignalLimit && load<int32_t>(kAttackSignal) == 0) {
                store<int32_t>(kAttackFrames, 0);
                store<int8_t>(kAttackLatch, 0);
            }
            if (load<int32_t>(kAttackFrames) > kAttackLimit) {
                store<int32_t>(kAttackFrames, 0);
                store<int8_t>(kAttackLatch, 0);
                store<int32_t>(kAttackSignal, 0);
            }
        }

        // A ball kept at one end.
        const auto ball_z = [&] { return load<float>(load<uint32_t>(ring() + kRingCurrent) + 16); };
        if (kEndDistance > std::fabs(ball_z())) {
            store<int32_t>(ring() + kRingEndFrames, 0);
        } else {
            const uint32_t endFrames = load<uint32_t>(ring() + kRingEndFrames) + 1;
            store<uint32_t>(ring() + kRingEndFrames, endFrames);
            if (static_cast<int32_t>(endFrames - 1) > kEndFramesLimit) {
                g_cpu.fr.f[13] = kLaunchZ;
                g_cpu.fr.f[15] = kLaunchX;
                const uint32_t direction = ball_z() > 0.0f ? kLaunchAway : 0u;
                g_cpu.fr.f[14] = kLaunchY;
                call_game(kRingLaunch, ring(), 1u, direction, kLaunchSpeed, kLaunchX, kLaunchY, kLaunchZ);
            }
        }

        if (event() != 0) {
            // The event's timer: tested before it is counted down.
            const int32_t timer = load<int32_t>(kEventTimer);
            store<int32_t>(kEventTimer, timer - 1);
            if (timer == 0) {
                const int32_t clock = event() == kEventGoal ? kGoalClock : kEventClock;
                const bool secondHalf = load<uint8_t>(match_record() + kMatchRecordHalf) == kSecondHalf;
                const uint32_t half = match_state() + (secondHalf ? kStateClockB : kStateClockA);
                store<int32_t>(half, load<int32_t>(half) + clock);
                call_game(kSetPhase, load<uint32_t>(kMatchEvent));
                store<uint32_t>(kMatchEvent, 0);
                store<uint32_t>(kEventFrames, 0);
                call_game(kClearPlayerCard);
            }
            if (event() != kEventGoal) store<uint32_t>(kEventFrames, load<uint32_t>(kEventFrames) + 1);
        } else {
            if (call_game<int32_t>(kCheckGoldenGoal) != 0 && call_game<int32_t>(kCheckSituation) != 0) {
                const auto request = [&] { return load<int32_t>(match_state() + kStateRequest); };
                // Phase 20 ends the play: at once when the state has no request and the
                // action code allows it, or when the request is 1, the mode setting has
                // frames, the request flag is clear and the match record's bytes +50
                // and +86 match (the flag is then raised). Otherwise play goes on.
                bool end = request() == 0 && call_game<int32_t>(kActionCode1) != 0;
                if (!end && call_game<int32_t>(kModeAllowedBits, 1u) != 0) {
                    const uint32_t setting = call_game<uint32_t>(kModeSettingC) & 0xFF;
                    if (load<uint32_t>(kModeFrames + 4 * setting) != 0 && request() == 1 &&
                        load<uint32_t>(kRequestFlag) == 0 &&
                        load<int8_t>(match_record() + 50) == load<int8_t>(match_record() + 86)) {
                        store<uint32_t>(kRequestFlag, 1);
                        end = true;
                    }
                }
                call_game(kSetPhase, static_cast<uint32_t>(end ? kPhaseEnd : kPhasePlay));
            }

            call_game(kCheckOutOfPlay, ring());
            const int32_t goalSide = load<int32_t>(ring() + kRingGoalSide);
            if (goalSide != kNone) {
                // A goal: the scorer is the passer when the pass mark is set, the owner is not the
                // scoring side and the passer plays for it; otherwise the last toucher.
                const uint32_t side = static_cast<uint32_t>(goalSide);
                const uint32_t conceding = side == 0 ? 1 : 0;
                uint32_t scorer;
                const auto passer_team = [&] {
                    const uint32_t passer = player_record(context, load<uint32_t>(ring() + kRingPasser));
                    return static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(passer + kPlayerTeam)));
                };
                if (load<int32_t>(ring() + kRingPassMark) != kNone && load<uint32_t>(ring() + kRingOwner) != side &&
                    passer_team() == side) {
                    scorer = load<uint32_t>(ring() + kRingPasser);
                } else {
                    scorer = load<uint32_t>(ring() + kRingToucher);
                }
                store<uint32_t>(mode_record() + kModeScorer, scorer);
                store<uint32_t>(mode_record() + kModeScorerSide, conceding);
                store<uint32_t>(mode_record() + kModeTeamSide, conceding);
                store<uint32_t>(mode_record() + kModeTeam, side);
                store<int32_t>(kMatchEvent, kEventGoal);
                store<int32_t>(kEventTimer, kGoalEventTime);
                call_game(kIncTeamCounter, side);
                const uint32_t score = MatchRecord(context).slot_at(side) + kMatchScoreByte;
                if (load<uint8_t>(score) < kMaxScore) {
                    store<int8_t>(score, static_cast<int8_t>(load<int8_t>(score) + 1));
                }
                if (load<int16_t>(match_state() + kStatePhase) == 3) call_game(kDrawTeamScores);

                // The crowd's cue for the goal.
                const int32_t scorerTeam = game_div(load<int32_t>(mode_record() + kModeScorer), kPlayersPerTeam);
                uint32_t cue;
                if (load<int32_t>(ring() + kRingGoalSide) != scorerTeam) {
                    cue = kCueOwnGoal;
                } else if (load<uint32_t>(load<uint32_t>(context.address + kSignalRecord) + 116) != 0 &&
                           load<uint8_t>(load<uint32_t>(ring() + kRingSideRecord) + 19) == 3) {
                    cue = kCueSignal;
                } else if (load<int8_t>(match_record() + 12) == kNone) {
                    cue = kCueDefault;
                } else if (load<int8_t>(match_record() + 50) == load<int8_t>(match_record() + 86)) {
                    cue = kCueMatched;
                } else {
                    // The leading side's counter against the other's (sign-extended, compared unsigned).
                    const int32_t lead = load<int8_t>(match_record() + 12);
                    const uint32_t slots = match_record() + 36;
                    const uint32_t own = static_cast<uint32_t>(
                        static_cast<int32_t>(load<int8_t>(slots + static_cast<uint32_t>(36 * lead) + 14)));
                    const uint32_t other = static_cast<uint32_t>(
                        static_cast<int32_t>(load<int8_t>(slots + static_cast<uint32_t>(36 * (1 - lead)) + 14)));
                    cue = own >= other ? kCueDefault : kCueBehind;
                }
                const uint32_t scorerRecord = player_record(context, load<uint32_t>(mode_record() + kModeScorer));
                if ((load<int8_t>(scorerRecord + kPlayerCelebration) & 0x80) != 0) {
                    // Below the own-goal cue, the cue is 1 when the last two touchers are of the scorer's team.
                    if (cue < kCueOwnGoal) {
                        const uint32_t touches = ring();
                        cue = kCueDefault;
                        const auto team_of = [&](uint32_t field) {
                            return game_div(load<int32_t>(touches + field), kPlayersPerTeam);
                        };
                        if (team_of(kRingPreviousToucher) == scorerTeam && team_of(kRingToucher) == scorerTeam) {
                            cue = kCueMatched;
                        }
                    }
                    call_game(kPlayEffectB, load<uint32_t>(kGoalEffects + 4 * cue));
                } else {
                    call_game(kBankRequestCued, load<uint32_t>(kGoalSounds + 4 * cue));
                }
                call_game(kSwapTeamLeader);
                call_game(kRecordGoalTime, side);
                store<uint8_t>(kRecordsLeft, 0);
                call_game(kAddScoreSituation, side);
                store<uint8_t>(kAttackLatch, 0);
            } else if (load<int32_t>(ring() + kRingOutSide) != kNone) {
                // The ball out of play; a ball out wide of the goal in open play clears the latch.
                if (std::fabs(load<float>(ring() + kRingOutX)) > kOutX && kOutY > load<float>(ring() + kRingOutY) &&
                    load<int32_t>(kMatchEvent) == 0) {
                    store<uint8_t>(kAttackLatch, 0);
                }
                call_game(kPlayEffect, kOutEffect);
                store<uint32_t>(mode_record() + kModeTeamSide, load<int32_t>(ring() + kRingOutSide) == 0 ? 1 : 0);
                store<uint32_t>(mode_record() + kModeTeam, load<uint32_t>(ring() + kRingOutSide));
                const auto latched_late = [&] {
                    return load<int8_t>(kAttackLatch) != 0 && load<int16_t>(match_state() + kStatePhase) != 1;
                };
                bool timed = true;
                switch (load<int32_t>(ring() + kRingOutKind)) {
                    case 1: store<int32_t>(kMatchEvent, kEventOut); break;
                    case 3: store<int32_t>(kMatchEvent, latched_late() ? kEventOutLatched : kEventOutKind3); break;
                    case 2: store<int32_t>(kMatchEvent, latched_late() ? kEventOutLatched : kEventOutKind2); break;
                    default: timed = false; break;
                }
                if (timed) store<uint32_t>(kEventTimer, kOutEventTime);
                call_game(kStartStateClip, load<uint32_t>(load<uint32_t>(context.address + kSideClipA)));
                call_game(kStartStateClip, load<uint32_t>(load<uint32_t>(context.address + kSideClipB)));
                call_game(kLateLeadCheck);
            } else if (load<int32_t>(mode_record() + kModeDecision) == 1) {
                // A decision taken: its team and point.
                call_game(kPlayEffect, kDecisionEffect);
                const uint32_t team = load<uint32_t>(mode_record() + kModeDecisionTeam);
                store<uint32_t>(mode_record() + kModeTeamSide, team == 0 ? 1 : 0);
                store<uint32_t>(mode_record() + kModeTeam, load<uint32_t>(mode_record() + kModeDecisionTeam));
                const auto decided = [&] {
                    return player_record(context, load<uint32_t>(mode_record() + kModeDecisionB));
                };
                store<float>(load<uint32_t>(context.address + kSceneRecord) + 36, load<float>(decided() + kPlayerX));
                store<float>(load<uint32_t>(context.address + kSceneRecord) + 40, load<float>(decided() + kPlayerZ));
                store<int32_t>(kMatchEvent, kEventDecision);
                store<uint32_t>(kEventTimer, kGoalEventTime);
            }
        }
    }
    g_cpu.fr.u[13] = savedFr13;
    g_cpu.fr.u[14] = savedFr14;
    g_cpu.fr.u[15] = savedFr15;
    tail_call_game(kDisplayStateStep, load<uint32_t>(context.address + kDisplayRecord));
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0BF422, match_play_phase_frame_step, game::match::play_phase_frame_step)
