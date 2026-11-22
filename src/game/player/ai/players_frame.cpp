// The per-frame step of the players record (the AI's shared record of both teams, run by the restart and match
// steps): it ages the record's and the ball's counters, drops the ball's sub-records when the ball has left its
// owner or turned away, clears the pass state of the teams' players at a dead ball, releases the kick record,
// rolls the record's latest values (+60/+64/+68/+72, the pass pair +188/+192), steps a pending request, sets the
// group flags, a point 6 ahead of the ball's sample (+236/+240) and the preferred player of the two teams' named
// players (+224/+228), and finally stores whether the record is in play (+212), which is also the result.
//
// Many words are only known by their offsets; they are named after what this step does with them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kResetSubRecords = 0x0C0AD7DE;   // ai_record_reset_entries(ball)
constexpr uint32_t kClearPassState = 0x0C0E75AC;    // player_clear_pass_state(ai)
constexpr uint32_t kClearPending = 0x0C096E72;      // ai_clear_pending(players)
constexpr uint32_t kPolarOffset = 0x0C0E4EF8;       // math_polar_offset16(angle, a out, b out, a, b, radius)
constexpr uint32_t kUpdateGroupFlags = 0x0C096D30;  // ai_update_group_flags(players)
constexpr uint32_t kPickPreferred = 0x0C0E40D4;     // player_pick_preferred(number, number) -> number
constexpr uint32_t kRecordInPlay = 0x0C096C4C;      // ai_record_in_play(players) -> 0/1

// Match context (r14).
constexpr uint32_t kContextAngle = 0;               // the angle routine: (x, z) -> binary angle
constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextKick = 16;
constexpr uint32_t kContextBall = 20;
constexpr uint32_t kContextTeams = 76;              // two team records
constexpr uint32_t kContextSecondTeam = 80;
constexpr uint32_t kContextPlayers = 196;           // player record per player number
constexpr uint32_t kPlayerCount = 22;

// World record.
constexpr uint32_t kWorldMode = 0;                  // signed byte: 2 is a dead ball
constexpr uint32_t kWorldSample = 14488;            // word: the ball's current track sample
constexpr uint32_t kWorldPreviousSample = 14492;    // word: the previous one
constexpr uint32_t kWorldOwner = 14504;             // word: number of the player owning the ball
constexpr uint32_t kWorldOwnerTeam = 14516;         // word: his team slot
constexpr uint32_t kWorldStopped = 14532;           // signed byte
constexpr uint32_t kWorldPlay = 14680;              // signed byte: 0 counts +232, 1 lets the team flags set +216
constexpr uint32_t kWorldFrames = 15492;            // word: frames counted by this step
constexpr uint32_t kWorldOptionRecord = 15496;      // word: record whose signed byte +16 is a code
// Track sample.
constexpr uint32_t kSampleHeading = 6;              // half-word: binary angle
constexpr uint32_t kSampleX = 8, kSampleZ = 16;     // floats
constexpr uint32_t kSampleSpeed = 20, kSampleRise = 24;   // floats

// Ball record.
constexpr uint32_t kBallClaim = 126;                // signed byte: claiming player number, -2 for none
constexpr uint32_t kBallTargetX = 88, kBallTargetZ = 92;  // floats
constexpr uint32_t kBallClaimFrames = 160;          // word: frames the claim lasted
constexpr uint32_t kBallWord164 = 164, kBallWord168 = 168;
constexpr uint32_t kBallTimer = 264;                // word: counts down while +268 is set
constexpr uint32_t kBallTimed = 268;                // signed byte: -2 for none
constexpr uint32_t kBallClaimKind = 320;            // word: 0 or 1, the play byte when the claim began

// Kick record.
constexpr uint32_t kKickState = 0, kKickRestart = 12, kKickTaker = 24, kKickTarget = 28;
constexpr uint32_t kKickBusy = 100, kKickFrames = 104;

// Team record.
constexpr uint32_t kTeamFirst = 4, kTeamLast = 44;  // words: player number range of the team
constexpr uint32_t kTeamFlags = 740;                // word: bits 2 and 3 set +216
constexpr uint32_t kTeamFocus = 776;                // word: number of the team's focus player
constexpr uint32_t kTeamNamed = 816;                // word: a named player number, -2 for none

// Player and AI records.
constexpr uint32_t kPlayerAi = 3328;
constexpr uint32_t kAiNumber = 4;                   // word: the player's number
constexpr uint32_t kAiMode = 24;                    // byte
constexpr uint32_t kAiFlag185 = 185;
constexpr uint32_t kAiPassMark = 214;               // signed byte: 1 while a pass is marked
constexpr uint32_t kAiEntry = 628;                  // word: action entry (id word +0)
constexpr uint32_t kAiWord852 = 852;

// Players record.
constexpr uint32_t kLatest = 60, kPrevious = 64, kLastChange = 68, kSameFrames = 72, kIncoming = 76;
constexpr uint32_t kWord108 = 108, kWord120 = 120;
constexpr uint32_t kRequest = 152;                  // word: 1 while a request is pending
constexpr uint32_t kRequestKind = 156;              // byte
constexpr uint32_t kRequestFrames = 164;            // word: frames left
constexpr uint32_t kRequestAge = 168;               // word
constexpr uint32_t kFrames = 184;
constexpr uint32_t kPasser = 188, kReceiver = 192;  // words: player numbers, -2 for none
constexpr uint32_t kNextPasser = 196, kNextReceiver = 200;
constexpr uint32_t kInPlay = 212;
constexpr uint32_t kTeamFlagged = 216;
constexpr uint32_t kPreferred = 224, kPreferredValue = 228;
constexpr uint32_t kQuietFrames = 232;
constexpr uint32_t kAheadA = 236, kAheadB = 240;    // floats

constexpr int32_t kNone = -2;
constexpr int32_t kPassEntry = 397;
constexpr int32_t kRequestAgeLimit = 45;
constexpr uint32_t kQuarterTurn = 16383;
constexpr float kSlowClaim = 0x1.199998p+0f;       // 1.0999999 (0x3F8CCCCC)
constexpr float kSlowClaimKind1 = 0x1.199998p-1f;  // 0.549999952 (0x3F0CCCCC)
constexpr float kAheadDistance = 6.0f;
constexpr uint32_t kLocalAheadA = 8, kLocalAheadB = 12;

void increment(uint32_t address) { store<uint32_t>(address, load<uint32_t>(address) + 1); }

}  // namespace

// ai_players_frame_step: see the file comment.
uint32_t players_frame_step(uint32_t players, ContextPointer context) {
    // r8-r13, pr and 24 bytes of locals (the point ahead at +8/+12).
    GuestFrame frame(52);
    const uint32_t ctx = context.address;
    const auto context_word = [&](uint32_t offset) { return load<uint32_t>(ctx + offset); };
    const auto world = [&]() { return context_word(kContextWorld); };
    const auto ball = [&]() { return context_word(kContextBall); };
    const auto kick = [&]() { return context_word(kContextKick); };
    const auto player_ai = [&](uint32_t number) {
        return load<uint32_t>(context_word(kContextPlayers + 4 * number) + kPlayerAi);
    };
    const int32_t claim = load<int8_t>(ball() + kBallClaim);
    const auto reset_sub_records = [&]() { call_game(kResetSubRecords, ball()); };

    // Counters.
    increment(players + kFrames);
    if (load<int8_t>(world() + kWorldPlay) == 0) {
        increment(players + kQuietFrames);
    } else {
        store<uint32_t>(players + kQuietFrames, 0);
    }
    if (load<int8_t>(ball() + kBallClaim) != kNone) {
        increment(ball() + kBallClaimFrames);
    } else {
        store<uint32_t>(ball() + kBallClaimFrames, 0);
    }
    if (load<int32_t>(kick() + kKickTaker) != kNone && load<int32_t>(kick() + kKickBusy) == 0) {
        increment(kick() + kKickFrames);
    } else {
        store<uint32_t>(kick() + kKickFrames, 0);
    }
    if (load<int8_t>(ball() + kBallTimed) != kNone) {
        store<int32_t>(ball() + kBallTimer, load<int32_t>(ball() + kBallTimer) - 1);
    } else {
        store<int32_t>(ball() + kBallTimer, -1);
    }
    if (load<int32_t>(ball() + kBallTimer) < 0) store<int8_t>(ball() + kBallTimed, kNone);

    // The ball's sub-records go at a restart, when the ball has left its claimer, when a fresh claim is slow, or
    // when the ball's target lies more than a quarter turn off its heading.
    if (load<int32_t>(kick() + kKickRestart) == 1 ||
        (claim != kNone && load<int32_t>(world() + kWorldOwner) != claim)) {
        reset_sub_records();
    } else if (load<int32_t>(ball() + kBallClaimFrames) != 0) {
        if (load<int32_t>(ball() + kBallClaimFrames) == 2) {
            store<int32_t>(ball() + kBallClaimKind, load<int8_t>(world() + kWorldPlay));
        }
        const int32_t kind = load<int32_t>(ball() + kBallClaimKind);
        const auto speed = [&]() { return load<float>(load<uint32_t>(world() + kWorldSample) + kSampleSpeed); };
        if ((kind == 0 && kSlowClaim > speed()) || (kind == 1 && kSlowClaimKind1 > speed())) reset_sub_records();
        if (claim != kNone) {
            const uint32_t sample = load<uint32_t>(world() + kWorldSample);
            const float dx = load<float>(ball() + kBallTargetX) - load<float>(sample + kSampleX);
            const float dz = load<float>(ball() + kBallTargetZ) - load<float>(sample + kSampleZ);
            const uint32_t direction =
                static_cast<uint16_t>(call_game<int32_t>(context_word(kContextAngle), context, dx, dz));
            const uint32_t sampleHeading = static_cast<uint32_t>(
                static_cast<int32_t>(load<int16_t>(load<uint32_t>(world() + kWorldSample) + kSampleHeading)));
            const int32_t gap = static_cast<int16_t>(direction - sampleHeading);
            const uint32_t size = static_cast<uint32_t>(gap >= 0 ? gap : -gap) & 0xFFFF;
            if (static_cast<int32_t>(size) > static_cast<int32_t>(kQuarterTurn)) reset_sub_records();
        }
    }

    // A dead or stopped ball, or one that starts to rise again, clears the teams' marked passes.
    {
        const uint32_t w = world();
        bool clearPasses = load<int8_t>(w + kWorldStopped) != 0 || load<int8_t>(w + kWorldMode) == 2;
        if (!clearPasses) {
            clearPasses = 0.0f > load<float>(load<uint32_t>(w + kWorldPreviousSample) + kSampleRise) &&
                          load<float>(load<uint32_t>(w + kWorldSample) + kSampleRise) > 0.0f;
        }
        if (clearPasses) {
            for (uint32_t teamOffset = 0; teamOffset < 8; teamOffset += 4) {
                const uint32_t team = context_word(kContextTeams + teamOffset);
                const uint32_t focus = load<uint32_t>(team + kTeamFocus);
                for (int32_t number = load<int32_t>(team + kTeamFirst); !(number > load<int32_t>(team + kTeamLast));
                     ++number) {
                    const uint32_t ai = player_ai(static_cast<uint32_t>(number));
                    if (load<uint32_t>(ai + kAiNumber) != focus && load<uint8_t>(ai + kAiMode) == 3 &&
                        load<int8_t>(ai + kAiPassMark) == 1) {
                        call_game(kClearPassState, ai);
                    }
                    store<uint8_t>(ai + kAiPassMark, 0);
                }
            }
        }
    }

    // The kick record lets go of its taker and target at a dead ball, or when the ball stopped for a code other
    // than 7 and 14.
    if (load<int32_t>(kick() + kKickTaker) != kNone && load<int32_t>(kick() + kKickState) == 0) {
        const uint32_t w = world();
        const uint8_t code = load<uint8_t>(load<uint32_t>(w + kWorldOptionRecord) + 16);
        bool release = load<int8_t>(w + kWorldMode) == 2;
        if (!release) release = load<int8_t>(w + kWorldStopped) != 0 && code != 7 && code != 14;
        if (release) {
            store<int32_t>(kick() + kKickTaker, kNone);
            store<int32_t>(kick() + kKickTarget, kNone);
        }
    }

    // Roll the latest values: +64 the previous one, +72 frames without change, +68 the last change.
    store<uint32_t>(players + kPrevious, load<uint32_t>(players + kLatest));
    const uint32_t incoming = load<uint32_t>(players + kIncoming);
    store<uint32_t>(players + kLatest, incoming);
    if (load<uint32_t>(players + kPrevious) == incoming) {
        increment(players + kSameFrames);
    } else {
        store<uint32_t>(players + kSameFrames, 0);
        store<uint32_t>(players + kLastChange, load<uint32_t>(players + kPrevious));
    }
    store<uint32_t>(ball() + kBallWord164, 0);
    store<uint32_t>(ball() + kBallWord164, load<uint32_t>(ball() + kBallWord168));
    store<uint32_t>(ball() + kBallWord168, 0);

    // The pass pair; a passer whose entry is no longer the pass (397) drops it.
    store<uint32_t>(players + kPasser, load<uint32_t>(players + kNextPasser));
    store<uint32_t>(players + kReceiver, load<uint32_t>(players + kNextReceiver));
    if (load<int32_t>(players + kPasser) != kNone) {
        const uint32_t passerAi = player_ai(load<uint32_t>(players + kPasser));
        if (load<int32_t>(load<uint32_t>(passerAi + kAiEntry)) != kPassEntry) {
            store<int32_t>(players + kReceiver, kNone);
            store<int32_t>(players + kPasser, kNone);
        }
    }

    // A pending request ages; at 45 frames the players' byte +185 is cleared, and it ends when its frames run out.
    if (load<int32_t>(players + kRequest) == 1) {
        if (load<uint8_t>(players + kRequestKind) == 1) {
            const int32_t age = load<int32_t>(players + kRequestAge) + 1;
            store<int32_t>(players + kRequestAge, age);
            if (age == kRequestAgeLimit) {
                for (uint32_t offset = 0; offset < 4 * kPlayerCount; offset += 4) {
                    store<uint8_t>(load<uint32_t>(context_word(kContextPlayers + offset) + kPlayerAi) + kAiFlag185, 0);
                }
            }
        }
        const int32_t left = load<int32_t>(players + kRequestFrames) - 1;
        store<int32_t>(players + kRequestFrames, left);
        if (left < 0) call_game(kClearPending, players);
    }

    {
        bool flagged = false;
        if (load<int8_t>(ball() + kBallClaim) != kNone && load<int8_t>(world() + kWorldPlay) == 1) {
            const uint32_t team = context_word(kContextTeams + 4 * load<uint32_t>(world() + kWorldOwnerTeam));
            flagged = (load<uint32_t>(team + kTeamFlags) & 0xC) != 0;
        }
        store<uint32_t>(players + kTeamFlagged, flagged ? 1 : 0);
    }

    // The point 6 ahead of the ball's sample, along its heading.
    {
        const uint32_t sample = load<uint32_t>(world() + kWorldSample);
        const uint32_t heading = static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(sample + kSampleHeading)));
        call_game(kPolarOffset, heading, frame[kLocalAheadA], frame[kLocalAheadB], load<float>(sample + kSampleX),
                  load<float>(sample + kSampleZ), kAheadDistance);
        store<float>(players + kAheadA, load<float>(frame[kLocalAheadA]));
        store<float>(players + kAheadB, load<float>(frame[kLocalAheadB]));
    }
    if (load<int32_t>(players + kWord120) != kNone) store<uint32_t>(players + kWord108, 1);
    call_game(kUpdateGroupFlags, players);

    // The preferred one of the two teams' named players, and his AI record's word +852.
    const auto named = [&](uint32_t teamWord) { return load<int32_t>(context_word(teamWord) + kTeamNamed); };
    bool havePreferred = true;
    if (named(kContextTeams) != kNone && named(kContextSecondTeam) != kNone) {
        store<uint32_t>(players + kPreferred,
                        call_game<uint32_t>(kPickPreferred, static_cast<uint32_t>(named(kContextTeams)),
                                            static_cast<uint32_t>(named(kContextSecondTeam))));
    } else if (named(kContextTeams) != kNone) {
        store<int32_t>(players + kPreferred, named(kContextTeams));
    } else if (named(kContextSecondTeam) != kNone) {
        store<int32_t>(players + kPreferred, named(kContextSecondTeam));
    } else {
        store<int32_t>(players + kPreferred, kNone);
        store<uint32_t>(players + kPreferredValue, 0);
        havePreferred = false;
    }
    if (havePreferred) {
        store<uint32_t>(players + kPreferredValue,
                        load<uint32_t>(player_ai(load<uint32_t>(players + kPreferred)) + kAiWord852));
    }

    increment(world() + kWorldFrames);
    const uint32_t inPlay = call_game<uint32_t>(kRecordInPlay, players);
    store<uint32_t>(players + kInPlay, inPlay);
    return inPlay;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C095D2E, ai_players_frame_step, game::player::players_frame_step)
