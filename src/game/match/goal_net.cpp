// Goal nets: the per-frame driver that detects the ball entering a goal and
// pushes the four net objects (0C2DDFD0, one per goal side and end) along.
//
// The ball's step is taken into the frame of the goal it is heading for: the
// depth behind the goal line (positive inside the net), the height, the
// lateral position, and half the step along each. A net is pushed with those
// six floats; 0C2DDF50 records whether the ball went in under the bar and
// between the posts (1) or into the net from outside the mouth (2).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kNetsInitialised = 0x0C2DDF48;    // u32: number of updates so far (0: first)
constexpr uint32_t kBallInNet = 0x0C2DDF50;          // u32: 0 no, 1 through the mouth, 2 from outside
constexpr uint32_t kNets = 0x0C2DDFD0;               // four net object pointers
constexpr uint32_t kNetHitMask = 0x0C2DDFE0;         // u8: kind bits of the nets hit in a goal
constexpr uint32_t kNetCount = 4;
constexpr uint32_t kNetsActive = 0x0C29E120;         // u32: nonzero while the nets animate

constexpr uint32_t kGoalNetTick = 0x0C0CBACE;        // goal_net_tick(net, six floats)
constexpr uint32_t kNetDeform = 0x0C0CB1BE;          // (net, six floats) - the net animation
constexpr uint32_t kNetMarkVertices = 0x0C0CBDB4;    // (net, vertex positions, vertex count)
constexpr uint32_t kNetNoopA = 0x0C116C5C;           // goal_net_update_hook_b_noop(net + 20)
constexpr uint32_t kNetNoopB = 0x0C116B9C;           // goal_net_update_hook_a_noop()
constexpr uint32_t kGoalNetCheckEntry = 0x0C0CC56E;  // goal_net_check_entry()

constexpr float kGoalLineX = 0x1.A4E9A2p+5f;         // 52.614 (0x425274D1)
constexpr float kPostZ = 0x1.D47AE0p+1f;             // 3.66 as the game stores it (0x406A3D70)
constexpr float kCrossbarHeight = 0x1.3851EAp+1f;    // 2.44 as the game stores it (0x401C28F5)

// World fields (the world is the controller's +4 record).
constexpr uint32_t kWorldCurrentBall = 0x3898, kWorldPreviousBall = 0x389C;
constexpr uint32_t kWorldGoalSide = 0x39A0;          // -2: no goal
constexpr uint32_t kWorldKindWord = 0x3B20;          // s16 event kind bits
constexpr int32_t kNoGoal = -2;

// Kind bits selecting a net, in net order.
constexpr int16_t kNetKindBits[kNetCount] = {64, 8, 16, 32};
constexpr int16_t kAllNetKinds = 120;
constexpr int16_t kPhaseGoalScored = 9;              // match state +0x10
constexpr int16_t kReplayMode8 = 8;                  // match state +0x04: skips the entry check

// The ball step in the frame of the goal it is heading for.
struct NetStep {
    float depth, height, lateral;
    float depth_step, height_step, lateral_step;    // half the step
};

uint32_t net_at(uint32_t index) { return load<uint32_t>(kNets + 4 * index); }

void push_net(uint32_t net, const NetStep& s) {
    call_game(kGoalNetTick, net, s.depth, s.height, s.lateral, s.depth_step, s.height_step, s.lateral_step);
}

}  // namespace

// goal_net_tick: while the nets animate, deforms `net` by the ball step
// (six floats, see NetStep) and then marks its vertices (a tail call).
void goal_net_tick(uint32_t net, float depth, float height, float lateral, float depth_step, float height_step,
                   float lateral_step) {
    if (load<uint32_t>(kNetsActive) == 0) return;
    {
        // Saved r13 and pr.
        GuestFrame frame(8);
        call_game(kNetDeform, net, depth, height, lateral, depth_step, height_step, lateral_step);
    }
    tail_call_game(kNetMarkVertices, net, load<uint32_t>(net + 12), load<int32_t>(net + 4));
}

// goal_net_update: the first call pushes every net with a zero step. Later
// calls classify the ball's entry into the goal ahead of it, push the net of
// the current end (or, on a goal, every net whose kind bit is set, then the
// current end's if it was not among them and the ball is in the net), record
// the goal's kind bits in 0C2DDFE0, and run the per-net and entry checks.
void goal_net_update(ContextPointer context) {
    // Saved r10..r13, fr12..fr15, pr and 12 bytes of locals.
    GuestFrame frame(48);
    if (load<uint32_t>(kNetsInitialised) == 0) {
        for (uint32_t i = 0; i < kNetCount; ++i) push_net(net_at(i), NetStep{});
        store<uint32_t>(kNetsInitialised, load<uint32_t>(kNetsInitialised) + 1);
        return;
    }

    const uint32_t world = load<uint32_t>(context.address + 4);
    const uint32_t current = load<uint32_t>(world + kWorldCurrentBall);
    const float x = load<float>(current + 8);
    const float y = load<float>(current + 12);
    const float z = load<float>(current + 16);
    const uint32_t previous = load<uint32_t>(world + kWorldPreviousBall);
    const float previousX = load<float>(previous + 8);

    NetStep step;
    step.height = y;
    step.depth_step = (x - previousX) * 0.5f;
    step.height_step = (y - load<float>(previous + 12)) * 0.5f;
    step.lateral_step = (z - load<float>(previous + 16)) * 0.5f;
    float previousDepth;
    if (x > 0.0f) {
        step.depth = x - kGoalLineX;
        previousDepth = previousX - kGoalLineX;
        step.lateral = z;
    } else {
        // The -x goal: mirror depth and lateral position.
        step.lateral_step = -step.lateral_step;
        step.depth = -kGoalLineX - x;
        previousDepth = -kGoalLineX - previousX;
        step.depth_step = -step.depth_step;
        step.lateral = -z;
    }

    if (load<uint32_t>(kBallInNet) != 0) {
        if (0.0f > step.depth) store<uint32_t>(kBallInNet, 0);
    } else if (step.depth_step > 0.0f && step.depth > 0.0f && !(previousDepth > 0.0f)) {
        const bool throughMouth = kPostZ > step.lateral && step.lateral > -kPostZ && kCrossbarHeight > step.height;
        store<uint32_t>(kBallInNet, throughMouth ? 1 : 2);
    }

    const uint32_t matchState = load<uint32_t>(context.address + 0x34);
    const int32_t goalSide = load<int32_t>(load<uint32_t>(context.address + 4) + kWorldGoalSide);
    int16_t kinds = load<int16_t>(load<uint32_t>(context.address + 4) + kWorldKindWord);
    if (load<int16_t>(matchState + 0x10) == kPhaseGoalScored && goalSide != kNoGoal) kinds = kAllNetKinds;

    if (kinds == 0) {
        // The original repeats these tests once; nothing can change in between.
        if (load<uint32_t>(kBallInNet) != 0 || goalSide != kNoGoal) {
            const uint32_t end = load<uint32_t>(load<uint32_t>(context.address + 0x34) + 0x2C) & 3;
            push_net(net_at(end), step);
        }
    } else {
        uint8_t pushed[kNetCount] = {0, 0, 0, 0};
        for (uint32_t i = 0; i < kNetCount; ++i) {
            if ((kinds & kNetKindBits[i]) == 0) continue;
            pushed[i] = 1;
            push_net(net_at(i), step);
        }
        const uint32_t end = load<uint32_t>(load<uint32_t>(context.address + 0x34) + 0x2C) & 3;
        if (pushed[end] == 0 && load<uint32_t>(kBallInNet) != 0) push_net(net_at(end), step);
    }

    if (load<int32_t>(load<uint32_t>(context.address + 4) + kWorldGoalSide) != kNoGoal) {
        store<int8_t>(kNetHitMask, static_cast<int8_t>(load<int8_t>(kNetHitMask) | kinds));
    }
    for (uint32_t i = 0; i < kNetCount; ++i) call_game(kNetNoopA, net_at(i) + 20);
    if (load<int16_t>(load<uint32_t>(context.address + 0x34) + 0x04) != kReplayMode8) call_game(kGoalNetCheckEntry);
    call_game(kNetNoopB);
}

// match_build_net_edges: rebuilds the edge table of a net from its chain of 32 points
// (xyz floats from net +12). The chain is first shifted by one point, each
// new point being its predecessor minus `offset` (the head becomes -offset),
// so the chain trails the moving end. Then, for 33 steps, gfx_triangle_normal_offsets turns
// a pair of consecutive chain points and the view direction (the camera
// position minus the current ball's) into two projected points, collected in
// two 33-entry tables of 24-byte rows on the stack; goal_net_compute_normals and
// engine_load_vertex_sets finish the table. The first three steps use the origin and the
// negated head instead of chain points. `extra` is handed through unchanged.
void build_net_edges(ContextPointer context, uint32_t net, float offset_x, float offset_y, float offset_z,
                     float extra) {
    constexpr uint32_t kProjectEdge = 0x0C0CC000;  // gfx_triangle_normal_offsets(4 outputs, 8 floats; 4 stack words)
    constexpr uint32_t kComputeEdges = 0x0C0CC0E4;  // goal_net_compute_normals(table)
    constexpr uint32_t kFillTable = 0x0C0CBEB4;  // engine_load_vertex_sets(table)
    constexpr uint32_t kChain = 12;  // 32 points of three floats in the net
    constexpr uint32_t kPointSize = 12;
    constexpr uint32_t kChainBytes = 31 * kPointSize;
    constexpr uint32_t kCamera = 28;  // controller: camera record, position at +0
    constexpr uint32_t kSteps = 33, kLeadSteps = 3;
    constexpr uint32_t kRowSize = 24, kSecondTable = 33 * kRowSize;

    // Locals of the original frame (above its 44 bytes of saved registers).
    constexpr uint32_t kFirstPoint = 0, kSecondPoint = 12;  // three floats each, gfx_triangle_normal_offsets's outputs
    constexpr uint32_t kView = 24;  // three floats
    constexpr uint32_t kLagOffset = 36;  // u32: byte offset of the lagging point
    constexpr uint32_t kLagZ = 40;  // float
    constexpr uint32_t kSavedWorld = 44;  // u32
    constexpr uint32_t kTable = 48;  // 2 x 33 rows of 24 bytes
    GuestFrame frame(1676);  // r8..r13, fr12..fr15, pr and 1632 bytes of locals

    if (load<uint32_t>(kNetsActive) == 0) return;

    const uint32_t chain = net + kChain;
    for (uint32_t at = kChainBytes; at > 0; at -= kPointSize) {
        const uint32_t to = chain + at, from = to - kPointSize;
        store<float>(to, load<float>(from) - offset_x);
        store<float>(to + 4, load<float>(from + 4) - offset_y);
        store<float>(to + 8, load<float>(from + 8) - offset_z);
    }
    store<float>(chain, -offset_x);
    store<float>(chain + 4, -offset_y);
    store<float>(chain + 8, -offset_z);

    store<float>(frame[kLagZ], 0.0f);
    const uint32_t world = load<uint32_t>(context.address + 4);
    const uint32_t camera = load<uint32_t>(context.address + kCamera);
    store<uint32_t>(frame[kSavedWorld], world);
    const uint32_t ball = load<uint32_t>(world + kWorldCurrentBall);
    store<float>(frame[kView], load<float>(camera) - load<float>(ball + 8));
    store<float>(frame[kView + 4], load<float>(camera + 4) - load<float>(ball + 12));
    store<float>(frame[kView + 8], load<float>(camera + 8) - load<float>(ball + 16));

    float lag_x = 0.0f, lag_y = 0.0f;
    for (uint32_t step = 0; step < kSteps; ++step) {
        const float view_x = load<float>(frame[kView]);
        const float view_y = load<float>(frame[kView + 4]);
        const float view_z = load<float>(frame[kView + 8]);
        {
            // The last four arguments go on the stack: a float, `extra`, and the second point's y and z outputs.
            GuestFrame arguments(16);
            store<uint32_t>(arguments[8], frame[kSecondPoint + 4]);
            store<uint32_t>(arguments[12], frame[kSecondPoint + 8]);
            store<float>(arguments[4], extra);
            if (step < kLeadSteps) {
                store<float>(arguments[0], -load<float>(chain + 8));
                const float head_y = load<float>(chain + 4);
                const float head_x = load<float>(chain);
                call_game(kProjectEdge, frame[kFirstPoint], frame[kFirstPoint + 4], frame[kFirstPoint + 8],
                          frame[kSecondPoint], 0.0f, 0.0f, 0.0f, view_x, view_y, view_z, -head_x, -head_y);
            } else {
                const uint32_t lag_offset = kPointSize * (step - kLeadSteps);
                store<uint32_t>(arguments[0], load<uint32_t>(frame[kLagZ]));
                store<uint32_t>(frame[kLagOffset], lag_offset);
                const uint32_t point = chain + lag_offset;
                call_game(kProjectEdge, frame[kFirstPoint], frame[kFirstPoint + 4], frame[kFirstPoint + 8],
                          frame[kSecondPoint], load<float>(point), load<float>(point + 4), load<float>(point + 8),
                          view_x, view_y, view_z, lag_x, lag_y);
            }
        }
        if (step >= kLeadSteps) {
            // The point just used becomes the lagging one of the next step.
            const uint32_t point = chain + load<uint32_t>(frame[kLagOffset]);
            lag_y = load<float>(point + 4);
            store<uint32_t>(frame[kLagZ], load<uint32_t>(point + 8));
            lag_x = load<float>(point);
        }
        // Both results are copied as raw words (fmov.s keeps every bit).
        const uint32_t row = frame[kTable] + kRowSize * step;
        for (uint32_t i = 0; i < 12; i += 4) store<uint32_t>(row + i, load<uint32_t>(frame[kFirstPoint] + i));
        for (uint32_t i = 0; i < 12; i += 4) {
            store<uint32_t>(row + kSecondTable + i, load<uint32_t>(frame[kSecondPoint] + i));
        }
    }
    call_game(kComputeEdges, frame[kTable]);
    call_game(kFillTable, frame[kTable]);
}

// goal_net_check_entry: during the replay of a goal, drives the net effect of the current effect record (the
// pointer at 0C2E1F50; its byte +8 says the ball is in the net, +9 that the sound was played).
//
// The goal record replayed (0C29E1A0 + 120 * the index at 0C29E15A) lists its events from +24, 12 bytes each (start
// frame s16 +0, player s8 +2), their count in the low 5 bits of byte +10. The net reacts from 16 frames before the
// second-last event starts - or before the one ahead of it, when the two were made by different players and the
// earlier player (index / 11: his team) is of the team the bitfield at +10 names (flipped by the match state's +84
// word in sub-state 15). Until the replay position (0C29E128) reaches that frame the effect is cleared; from then
// on the effect's edges are rebuilt from the ball's step. Once the goal of the day is matched (its points equal to
// the best, which is above zero) or - in sub-state 15 - the side's slot has flag 0x10, the ball counts as in the
// net and, the first time, a sound is played: in sub-state 15 the one picked by a 5-bit field of the record's +16
// word (which field depends on the side), otherwise the one picked by the goal records left (0C29EC69).
void goal_net_check_entry(ContextPointer context) {
    constexpr uint32_t kCurrentEffect = 0x0C2E1F50;  // u32: the effect record
    constexpr uint32_t kEffectInNet = 8, kEffectSoundPlayed = 9;  // effect record: u8 flags
    constexpr uint32_t kCaptureMode = 0x0C29E168;  // s8: 5 while a replay plays
    constexpr int8_t kPlayback = 5;
    constexpr uint32_t kGoalRecords = 0x0C29E1A0, kGoalRecordSize = 120;
    constexpr uint32_t kGoalIndex = 0x0C29E15A;  // u8
    constexpr uint32_t kRecordCount = 10;  // goal record: s8, low 5 bits; bitfields at the halfword
    constexpr uint32_t kRecordEvents = 24, kEventSize = 12, kEventPlayer = 2;
    constexpr uint32_t kRecordTeamField = 0x0402;  // bitfield of the halfword at +10: offset 4, width 2
    constexpr uint32_t kRecordFlags = 16;  // goal record: u32 bitfields
    constexpr uint32_t kOwnField = 0x0005, kOtherField = 0x1005;  // offset 0 / 16, width 5
    constexpr int32_t kPlayersPerTeam = 11, kLeadFrames = 16;
    constexpr uint32_t kReplayPosition = 0x0C29E128;  // s32
    constexpr uint32_t kGoalPoints = 0x0C2E4878;  // u32: points of the replayed goal
    constexpr uint32_t kGoalOfTheDayBest = 0x0C2E486C;  // s16
    constexpr uint32_t kScoringSide = 0x0C25B785;  // s8
    constexpr uint32_t kRecordsLeft = 0x0C29EC69;  // u8
    constexpr uint32_t kGoalSounds = 0x0C140B08;  // u32 sound per index
    constexpr uint32_t kSlotGoalFlag = 0x10;
    constexpr uint32_t kStateWord10 = 10, kStateSub = 16, kStateWord20 = 20, kStateSideFlip = 84;
    constexpr int16_t kWord10Replay = 2, kSubWaiting = 13, kWord20Ready = 5, kSubFinal = 15;
    constexpr float kEdgeParameter = 0x1.8D2E4Ep-4f;  // 0.09696799 (0x3DC69727), handed to the edge builder
    constexpr uint32_t kClearSlots = 0x0C0CC0AC;  // util_clear_slots(effect)
    constexpr uint32_t kBuildNetEdges = 0x0C0CC36C;  // match_build_net_edges(effect, x, y, z, extra)
    constexpr uint32_t kPlaySound = 0x0C116052;  // snd_play_se_command_3(sound)
    const auto state = [&context]() { return load<uint32_t>(context.address + 0x34); };
    const auto effect = []() { return load<uint32_t>(kCurrentEffect); };
    const auto event_at = [](uint32_t record, int32_t index) {
        return record + kRecordEvents + kEventSize * static_cast<uint32_t>(index);
    };

    // Saved r8, r10..r13, pr, macl and one local.
    GuestFrame frame(32);
    store<uint8_t>(effect() + kEffectInNet, 0);
    if (load<int8_t>(kCaptureMode) != kPlayback) return;
    if (load<int16_t>(state() + kStateWord10) != kWord10Replay) return;
    if (load<int16_t>(state() + kStateSub) == kSubWaiting && load<int16_t>(state() + kStateWord20) != kWord20Ready) {
        return;
    }

    const uint32_t record = kGoalRecords + kGoalRecordSize * load<uint8_t>(kGoalIndex);
    const int32_t count = load<int8_t>(record + kRecordCount) & 0x1F;
    const uint32_t secondLast = event_at(record, count - 2);
    int32_t start = load<int16_t>(secondLast) - kLeadFrames;
    if (count > 2) {
        const uint32_t ahead = event_at(record, (load<int8_t>(record + kRecordCount) & 0x1F) - 3);
        const uint32_t flip =
            load<int16_t>(state() + kStateSub) == kSubFinal ? load<uint32_t>(state() + kStateSideFlip) : 0;
        const int32_t aheadPlayer = load<int8_t>(ahead + kEventPlayer);
        if (aheadPlayer != load<int8_t>(secondLast + kEventPlayer)) {
            const int32_t team = game_div(aheadPlayer, kPlayersPerTeam);
            if (static_cast<uint32_t>(team) == (bitfield_extract_s16(record + kRecordCount, kRecordTeamField) ^ flip)) {
                start = load<int16_t>(ahead) - kLeadFrames;
            }
        }
    }
    if (start >= load<int32_t>(kReplayPosition)) {
        call_game(kClearSlots, effect());
        return;
    }

    const uint32_t world = load<uint32_t>(context.address + 4);
    const uint32_t current = load<uint32_t>(world + kWorldCurrentBall);
    const uint32_t previous = load<uint32_t>(world + kWorldPreviousBall);
    const float dz = load<float>(current + 16) - load<float>(previous + 16);
    const float dy = load<float>(current + 12) - load<float>(previous + 12);
    const float dx = load<float>(current + 8) - load<float>(previous + 8);
    call_game(kBuildNetEdges, effect(), dx, dy, dz, kEdgeParameter);

    const int32_t best = load<int16_t>(kGoalOfTheDayBest);
    if (!(load<uint32_t>(kGoalPoints) == static_cast<uint32_t>(best) && best > 0)) {
        if (load<int16_t>(state() + kStateSub) != kSubFinal) return;
        const uint32_t side = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(kScoringSide))) ^
                              load<uint32_t>(state() + kStateSideFlip);
        if ((MatchRecord(context).slot(side).flags() & kSlotGoalFlag) == 0) return;
    }
    store<uint8_t>(effect() + kEffectInNet, 1);
    if (load<int8_t>(effect() + kEffectSoundPlayed) != 0) return;
    const bool ownSide =
        bitfield_extract_s16(record + kRecordCount, kRecordTeamField) == load<uint32_t>(state() + kStateSideFlip);
    const uint32_t field = bitfield_extract_u32(record + kRecordFlags, ownSide ? kOwnField : kOtherField) - 1;
    const uint32_t sound = load<int16_t>(state() + kStateSub) == kSubFinal
                               ? static_cast<uint32_t>(game_mod(static_cast<int32_t>(field), 3))
                               : 2 - static_cast<uint32_t>(load<uint8_t>(kRecordsLeft));
    call_game(kPlaySound, load<uint32_t>(kGoalSounds + 4 * sound));
    store<uint8_t>(effect() + kEffectSoundPlayed, 1);
}

// goal_net_mark_vertices(net, positions, count) @0C0CBDB4 (formerly goal_net_tick_entry_plus_742_bytes): for each of
// `count` vertices (40 bytes apart in `positions`, three floats at the start) and for each of the two vertex
// records the net's table (the pointer at +16, two words a vertex) names, when set: the position is stored in the
// net's model record at that offset (record table 0C302CCC by the net's +24) and the first float's word is marked by
// setting its bit 0. Does nothing for a count of 0 or less.
void goal_net_mark_vertices(uint32_t net, uint32_t positions, int32_t count) {
    constexpr uint32_t kModelRecords = 0x0C302CCC;     // model record pointers
    constexpr uint32_t kNetModel = 24, kNetVertexTable = 16;
    constexpr uint32_t kVertexBytes = 40, kPairBytes = 8, kMark = 1;
    const uint32_t model = load<uint32_t>(kModelRecords + (load<uint32_t>(net + kNetModel) << 2));
    uint32_t table = load<uint32_t>(net + kNetVertexTable);
    if (!(count > 0)) return;
    for (int32_t vertex = 0; vertex < count;) {
        for (uint32_t pair = 0; pair < kPairBytes; pair += 4) {
            const uint32_t offset = load<uint32_t>(table + pair);
            if (offset == 0) continue;
            const uint32_t record = load<uint32_t>(table + pair) + model;
            store<uint32_t>(record, load<uint32_t>(positions));
            store<uint32_t>(record, load<uint32_t>(record) | kMark);
            store<uint32_t>(load<uint32_t>(table + pair) + model + 4, load<uint32_t>(positions + 4));
            store<uint32_t>(load<uint32_t>(table + pair) + model + 8, load<uint32_t>(positions + 8));
        }
        ++vertex;
        positions += kVertexBytes;
        table += kPairBytes;
        if (vertex < count) loop_back_edge(0x0C0CBDCA);
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C0CBACE, goal_net_tick, game::match::goal_net_tick)
VS2_GAME_FUNCTION(0x0C0CBB24, goal_net_update, game::match::goal_net_update)
VS2_GAME_FUNCTION(0x0C0CC36C, match_build_net_edges, game::match::build_net_edges)
VS2_GAME_FUNCTION(0x0C0CC56E, goal_net_check_entry, game::match::goal_net_check_entry)
VS2_GAME_FUNCTION(0x0C0CBDB4, goal_net_mark_vertices, game::match::goal_net_mark_vertices)
