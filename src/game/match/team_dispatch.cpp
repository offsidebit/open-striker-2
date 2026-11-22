// The per-frame team step of the match phases: after the team selection is
// reset, the team of one side is updated by the handler of the match mode
// (word +0 of the controller's +0x08 record).
//
// Most of the work is queueing player events (player_event_queue2_push and
// its variants): an event code for a player index, some with a target point.
// Player indices name entries of the controller's player table (+0xC4); -2 is
// "no player". A player whose linked record (+0xD00) has a non-zero byte at
// +120 gets no target events.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match_record.h"
#include "sh4ctx.h"

namespace vs2::game::match {
namespace {

// Game functions called from here.
constexpr uint32_t kResetSelection = 0x0C104C20;     // match_reset_team_selection_b(selection)
constexpr uint32_t kPushEvent = 0x0C104CD0;          // player_event_queue2_push(player, code)
constexpr uint32_t kPushEventExtra = 0x0C104D78;     // player_event_queue2_push_ex(player, code, extra)
constexpr uint32_t kPushEventPoint = 0x0C104E0E;     // player_event_queue2_push_values(player, code, x, z)

constexpr int32_t kNoPlayer = -2;

// Match controller fields.
constexpr uint32_t kModeRecord = 0x08;               // word +0: match mode; word +4: play mode
constexpr uint32_t kSlotRecords = 0x14;              // 44-byte records per side; +296/+300 floats
constexpr uint32_t kSceneRecord = 0x18;              // byte +10: scene; s8 +11..+13: player indices
constexpr uint32_t kSelection = 0x2C;                // the team selection record
constexpr uint32_t kMatchStateRecord = 0x34;
constexpr uint32_t kTeams = 0x4C;
constexpr uint32_t kPlayers = 0xC4;

// Team record fields.
constexpr uint32_t kTeamFirstPlayer = 4, kTeamSecondPlayer = 8, kTeamMiddlePlayer = 20, kTeamLastPlayer = 44;
constexpr uint32_t kTeamMarker = 796, kTeamMarked = 792;    // words: player indices

// Player record fields.
constexpr uint32_t kPlayerLink = 3328;               // word: linked record
constexpr uint32_t kLinkBusy = 120;                  // s8 of the linked record
constexpr uint32_t kLinkTargetX = 464, kLinkTargetZ = 468;

uint32_t player_record(ContextPointer context, uint32_t index) {
    return load<uint32_t>(context.address + kPlayers + 4 * index);
}

uint32_t team_record(ContextPointer context, uint32_t side) {
    return load<uint32_t>(context.address + kTeams + 4 * (side & 0xFF));
}

// The player's linked record has its busy byte clear.
bool player_free(ContextPointer context, uint32_t index) {
    return load<int8_t>(load<uint32_t>(player_record(context, index) + kPlayerLink) + kLinkBusy) == 0;
}

void push_event(uint32_t player, uint32_t code) { call_game(kPushEvent, player, code); }

void push_event_point(uint32_t player, uint32_t code, float x, float z) {
    call_game(kPushEventPoint, player, code, x, z);
}

// An event with the target point the player's linked record holds.
void push_event_at_link_target(ContextPointer context, uint32_t player, uint32_t code) {
    const uint32_t link = load<uint32_t>(player_record(context, player) + kPlayerLink);
    push_event_point(player, code, load<float>(link + kLinkTargetX), load<float>(link + kLinkTargetZ));
}

// Mode 2: the scripted scenes. Event codes by scene of the controller's +0x18
// record (byte +10) and the match sub-state:
//   * sub-state 12: once the word at 0C29E19E passes 1130, code 25 for every
//     player whose number (s8 +13) mod 11, times 10, is below that word minus
//     1130 - the players join one by one;
//   * sub-state 19: code 24 for the team's players +4, +20 and +44;
//   * scene 2: code 21 for the marker (+796), 22 for the scene's player +13 and
//     a code 17 point event for the scene's players +11 and +12 unless one of
//     them is already named;
//   * scene 3: code 21 for the marker and a code 17 point event for the scene's
//     player +11;
//   * scene 4: code 21 for the marker, 16 for every other player from +8 on
//     except the marked one (+792);
//   * scene 5: a code 20 point event for the side's slot player (s8 +39 of its
//     44-byte slot record) at the slot point (+296/+300 of the slot records)
//     moved 10 units further along the line from the player through it;
//   * otherwise, in sub-state 23 before frame 1440 of the state: code 25 for
//     every player of the team.
void scene_events(ContextPointer context, uint32_t side) {
    constexpr uint32_t kFrameBytes = 36;             // five saved registers, pr, MACL and two float locals
    constexpr uint32_t kSubstate = 0x10, kStateFrames = 0x20;
    constexpr uint32_t kSceneByte = 10, kScenePlayerA = 11, kScenePlayerB = 12, kScenePlayerC = 13;
    constexpr uint32_t kJoinCounter = 0x0C29E19E;    // u16
    constexpr int32_t kJoinStart = 1130;
    constexpr int32_t kNumberSpread = 11, kJoinStep = 10;
    constexpr uint32_t kSlotRecordBytes = 44, kSlotPlayer = 39, kSlotPointX = 296, kSlotPointZ = 300;
    constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;
    constexpr uint32_t kPlayerNumber = 13;
    constexpr float kApproach = 10.0f;
    constexpr uint32_t kPolarOffset = 0x0C0E4EF8;    // math_polar_offset16(angle, &x, &z, x, z, radius)
    constexpr int32_t kStateFramesLimit = 1440;

    const SavedMacl savedMacl;
    GuestFrame frame(kFrameBytes);
    const uint32_t team = team_record(context, side);
    const auto substate = [&] {
        return load<int16_t>(load<uint32_t>(context.address + kMatchStateRecord) + kSubstate);
    };
    const auto team_word = [&](uint32_t offset) { return load<int32_t>(team + offset); };
    const auto scene_player = [&](uint32_t offset) {
        return static_cast<int32_t>(load<int8_t>(load<uint32_t>(context.address + kSceneRecord) + offset));
    };
    const auto scene = [&] { return load<uint8_t>(load<uint32_t>(context.address + kSceneRecord) + kSceneByte); };

    const int16_t sub = substate();
    if (sub == 12) {
        if (load<uint16_t>(kJoinCounter) <= kJoinStart) return;
        for (int32_t player = team_word(kTeamFirstPlayer); player <= team_word(kTeamLastPlayer); ++player) {
            const uint32_t index = static_cast<uint32_t>(player);
            const int32_t number = load<int8_t>(player_record(context, index) + kPlayerNumber);
            const int32_t delay = kJoinStep * game_mod(number, kNumberSpread);
            if (delay < load<uint16_t>(kJoinCounter) - kJoinStart) push_event(index, 25);
        }
        return;
    }
    if (sub == 19) {
        push_event(static_cast<uint32_t>(team_word(kTeamFirstPlayer)), 24);
        push_event(static_cast<uint32_t>(team_word(kTeamMiddlePlayer)), 24);
        push_event(static_cast<uint32_t>(team_word(kTeamLastPlayer)), 24);
        return;
    }

    const uint8_t sceneCode = scene();
    if (sceneCode == 2) {
        const int32_t marker = team_word(kTeamMarker);
        const int32_t first = scene_player(kScenePlayerA);
        const int32_t third = scene_player(kScenePlayerC);
        const int32_t second = scene_player(kScenePlayerB);
        if (marker != kNoPlayer) push_event(static_cast<uint32_t>(marker), 21);
        if (third != kNoPlayer) push_event(static_cast<uint32_t>(third), 22);
        if (first != kNoPlayer && first != marker && first != third) {
            push_event_at_link_target(context, static_cast<uint32_t>(first), 17);
        }
        if (second == kNoPlayer || second == third || second == marker) return;
        push_event_at_link_target(context, static_cast<uint32_t>(second), 17);
        return;
    }
    if (sceneCode == 3) {
        const int32_t marker = team_word(kTeamMarker);
        const int32_t first = scene_player(kScenePlayerA);
        if (marker != kNoPlayer) push_event(static_cast<uint32_t>(marker), 21);
        if (first == kNoPlayer || first == marker) return;
        push_event_at_link_target(context, static_cast<uint32_t>(first), 17);
        return;
    }

    const uint8_t laterScene = scene();
    if (laterScene == 4) {
        push_event(static_cast<uint32_t>(team_word(kTeamMarker)), 21);
        for (int32_t player = team_word(kTeamSecondPlayer); player <= team_word(kTeamLastPlayer); ++player) {
            if (team_word(kTeamMarked) != player && team_word(kTeamMarker) != player) {
                push_event(static_cast<uint32_t>(player), 16);
            }
        }
        return;
    }
    if (laterScene == 5) {
        const uint32_t slotOffset = multiply_u16(kSlotRecordBytes, side & 0xFF);
        const uint32_t slot = load<uint32_t>(context.address + kSlotRecords) + slotOffset;
        const int32_t slotPlayer = load<int8_t>(slot + kSlotPlayer);
        if (slotPlayer == kNoPlayer) return;
        const uint32_t player = player_record(context, static_cast<uint32_t>(slotPlayer));
        // The point and the moved point live in two locals whose addresses the offset routine takes.
        const uint32_t pointX = frame[4], pointZ = frame[0];
        store<float>(pointX, load<float>(load<uint32_t>(context.address + kSlotRecords) + kSlotPointX));
        store<float>(pointZ, load<float>(load<uint32_t>(context.address + kSlotRecords) + kSlotPointZ));
        const float dz = load<float>(pointZ) - load<float>(player + kPlayerZ);
        const float dx = load<float>(pointX) - load<float>(player + kPlayerX);
        const uint32_t angleRoutine = load<uint32_t>(context.address);
        const int32_t angle = static_cast<int16_t>(call_game<int32_t>(angleRoutine, dx, dz));
        call_game(kPolarOffset, static_cast<uint32_t>(angle) & 0xFFFF, pointX, pointZ, load<float>(pointX),
                  load<float>(pointZ), kApproach);
        push_event_point(static_cast<uint32_t>(slotPlayer), 20, load<float>(pointX), load<float>(pointZ));
        return;
    }
    const uint32_t state = load<uint32_t>(context.address + kMatchStateRecord);
    if (load<int16_t>(state + kSubstate) != 23 || load<int32_t>(state + kStateFrames) >= kStateFramesLimit) return;
    for (int32_t player = team_word(kTeamFirstPlayer); player <= team_word(kTeamLastPlayer); ++player) {
        push_event(static_cast<uint32_t>(player), 25);
    }
}

// Mode 0: normal play. The team's players and codes are updated, the play
// mode (word +4 of the +0x08 record) queues its events - except in play mode
// 10, which stops the step there - and the selection record's players get
// their target events:
//   * the lead player (+0) code 3 at the point +4/+8;
//   * three supporting players (+12..+20) code 11 at their points (+24../+36..);
//   * two more players (+48/+52) code 10 at their points (+56../+64..);
//   * the team's player +632 code 4 and the players +644/+648 code 2 with the
//     words +652/+656.
// Finally, when the +0x08 record has a pending request (+152 = 1, byte +156 =
// 1) and the team's byte for the ball's side of five times its float +72
// (+60 beyond it, +61 otherwise) is 2, the request is cleared.
void play_events(ContextPointer context, uint32_t side) {
    constexpr uint32_t kFrameBytes = 24;             // five saved registers and pr
    constexpr uint32_t kActionStates = 0x0C101E40;   // team_update_action_targets(team)
    constexpr uint32_t kUpdateCodes = 0x0C100848;    // team_update_codes(team)
    constexpr uint32_t kUpdateRoles = 0x0C100B2C;    // team_update_role_codes(team)
    constexpr uint32_t kChooseMarked = 0x0C100DB2;   // team_choose_marked_pair(team)
    constexpr uint32_t kUpdateTarget = 0x0C101014;   // team_update_target_slot(team)
    constexpr uint32_t kSelectCandidate = 0x0C100780;  // team_select_candidate(team)
    constexpr uint32_t kAssignAttackerMarks = 0x0C10140C;   // team_assign_attacker_marks(team)
    constexpr uint32_t kQueueContact = 0x0C1059D4;   // player_queue_event9_if_needed(side)
    constexpr uint32_t kQueueChanged = 0x0C1055E2;   // player_queue_event6_if_changed(side)
    constexpr uint32_t kQueueEntry = 0x0C105606;     // team_queue_entry_events(side)
    constexpr uint32_t kQueueTargets = 0x0C1056E8;   // team_queue_target_events(side)
    constexpr uint32_t kQueueLead = 0x0C1054D8;      // team_queue_lead_events(side)
    constexpr uint32_t kCutPoint = 0x0C105A2C;       // team_cut_point(selection, side)
    constexpr uint32_t kMarking = 0x0C105CBC;        // team_choose_support_players(selection, side)
    constexpr uint32_t kTargetPoint = 0x0C1061A8;    // team_entry_update_target_point(selection, side)
    constexpr uint32_t kClearPending = 0x0C096E72;   // ai_clear_pending(record)
    constexpr int32_t kPlayModeStop = 10;

    // Selection record fields.
    constexpr uint32_t kLead = 0, kLeadX = 4, kLeadZ = 8;
    constexpr uint32_t kSupport = 12, kSupportX = 24, kSupportZ = 36, kSupportCount = 3;
    constexpr uint32_t kOuter = 48, kOuterX = 56, kOuterZ = 64, kOuterCount = 2;
    // Team record fields.
    constexpr uint32_t kTeamCover = 632, kTeamPairs = 644, kTeamPairWords = 652, kTeamPairCount = 2;
    constexpr uint32_t kTeamReach = 72;              // float
    constexpr uint32_t kTeamBeyondByte = 60, kTeamWithinByte = 61;
    constexpr float kReachScale = 5.0f;
    // Request fields of the +0x08 record and the ball position.
    constexpr uint32_t kRequest = 152, kRequestByte = 156;
    constexpr uint32_t kRingRecord = 0x04, kRingCurrent = 14488, kEntryX = 8;

    {
        GuestFrame frame(kFrameBytes);
        const uint32_t team = team_record(context, side);
        const uint32_t selection = load<uint32_t>(context.address + kSelection);
        call_game(kActionStates, team);
        call_game(kUpdateCodes, team);
        call_game(kUpdateRoles, team);
        call_game(kChooseMarked, team);
        call_game(kUpdateTarget, team);
        call_game(kSelectCandidate, team);
        call_game(kAssignAttackerMarks, team);

        switch (load<int32_t>(load<uint32_t>(context.address + kModeRecord) + 4)) {
        case 0:
        case 1:
        case 2:
        case 4:
            call_game(kQueueContact, side);
            break;
        case 3:
            call_game(kQueueChanged, side);
            break;
        case 5:
            call_game(kQueueEntry, side);
            break;
        case 6:
        case 7:
            call_game(kQueueTargets, side);
            break;
        case 8:
        case 9:
            call_game(kQueueLead, side);
            break;
        case kPlayModeStop:
            return;
        default:
            break;
        }

        const auto word = [](uint32_t address) { return load<int32_t>(address); };
        call_game(kCutPoint, selection, side);
        if (word(selection + kLead) != kNoPlayer && player_free(context, load<uint32_t>(selection + kLead))) {
            push_event_point(load<uint32_t>(selection + kLead), 3, load<float>(selection + kLeadX),
                             load<float>(selection + kLeadZ));
        }
        call_game(kMarking, selection, side);
        for (uint32_t i = 0; i < kSupportCount; ++i) {
            const int32_t player = word(selection + kSupport + 4 * i);
            if (player == kNoPlayer || !player_free(context, static_cast<uint32_t>(player))) continue;
            push_event_point(static_cast<uint32_t>(player), 11, load<float>(selection + kSupportX + 4 * i),
                             load<float>(selection + kSupportZ + 4 * i));
        }
        call_game(kTargetPoint, selection, side);
        for (uint32_t i = 0; i < kOuterCount; ++i) {
            const int32_t player = word(selection + kOuter + 4 * i);
            if (player == kNoPlayer || !player_free(context, static_cast<uint32_t>(player))) continue;
            push_event_point(static_cast<uint32_t>(player), 10, load<float>(selection + kOuterX + 4 * i),
                             load<float>(selection + kOuterZ + 4 * i));
        }
        if (word(team + kTeamCover) != kNoPlayer && player_free(context, load<uint32_t>(team + kTeamCover))) {
            push_event(load<uint32_t>(team + kTeamCover), 4);
        }
        for (uint32_t i = 0; i < kTeamPairCount; ++i) {
            const int32_t player = word(team + kTeamPairs + 4 * i);
            if (player == kNoPlayer || !player_free(context, static_cast<uint32_t>(player))) continue;
            const uint32_t extra = load<uint32_t>(team + kTeamPairWords + 4 * i);
            call_game(kPushEventExtra, static_cast<uint32_t>(player), 2u, extra);
        }

        const uint32_t modeRecord = load<uint32_t>(context.address + kModeRecord);
        if (load<int32_t>(modeRecord + kRequest) != 1 || load<uint8_t>(modeRecord + kRequestByte) != 1) return;
        const float reach = load<float>(team + kTeamReach) * kReachScale;
        const uint32_t ballEntry = load<uint32_t>(load<uint32_t>(context.address + kRingRecord) + kRingCurrent);
        const uint32_t byteOffset = load<float>(ballEntry + kEntryX) > reach ? kTeamBeyondByte : kTeamWithinByte;
        if (load<int8_t>(team + byteOffset) != 2) return;
    }
    tail_call_game(kClearPending, load<uint32_t>(context.address + kModeRecord));
}

// Modes 1 and 3: a team routine on the side, then a second one as the
// last step (both take the side as a sign-extended byte).
void side_routines(uint32_t side, uint32_t first, uint32_t last) {
    const uint32_t sideByte = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(side)));
    {
        GuestFrame frame(8);   // pr and the side byte
        call_game(first, sideByte);
    }
    tail_call_game(last, sideByte);
}

}  // namespace

// team_dispatch_by_mode: resets the team selection, then runs the handler of
// the match mode on `side`: 0 normal play, 1 and 3 team routine pairs, 2 the
// scripted scenes; other modes do nothing more.
void team_dispatch_by_mode(ContextPointer context, uint32_t selection, uint32_t side) {
    constexpr uint32_t kMode1First = 0x0C0B8B76, kMode1Last = 0x0C0B7E7E;   // team_dispatch_side_routine_a, sub_0c0b7e7e
    constexpr uint32_t kMode3First = 0x0C0B73EC, kMode3Last = 0x0C0B77E8;   // team_choose_action_code, sub_0c0b77e8
    {
        GuestFrame frame(8);   // one saved register and pr
        call_game(kResetSelection, selection);
    }
    switch (load<int32_t>(load<uint32_t>(context.address + kModeRecord))) {
    case 0:
        play_events(context, side);
        break;
    case 1:
        side_routines(side, kMode1First, kMode1Last);
        break;
    case 2:
        scene_events(context, side);
        break;
    case 3:
        side_routines(side, kMode3First, kMode3Last);
        break;
    default:
        break;
    }
}

// ball_request_indexed_action: requests (ball_set_action_request, a tail call) for `owner` one of five action tables,
// chosen by `index` % 5 (the caller passes the owner's word +8): 0C139680, 0C1396A0, 0C1396C0, 0C139880 or 0C1396E0,
// each with the arguments 0 and 6. A negative remainder requests nothing.
void request_indexed_action(int32_t index, uint32_t owner) {
    constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;   // ball_set_action_request(owner, table, a, b)
    constexpr uint32_t kTables[] = {0x0C139680, 0x0C1396A0, 0x0C1396C0, 0x0C139880, 0x0C1396E0};
    constexpr int32_t kTableCount = 5;
    constexpr uint32_t kRequestA = 0, kRequestB = 6;
    const int32_t choice = game_mod(index, kTableCount);
    if (choice < 0 || choice >= kTableCount) return;
    tail_call_game(kSetActionRequest, owner, kTables[choice], kRequestA, kRequestB);
}

// match_pair_for_duel: pairs the match objects `first` and `second` (indices into the controller's object table) for a
// duel. The heading from the second to the first ((x, z) at +1136/+1144, through the context's direction routine)
// and the midpoint of the two go to both players' AI slot records (object +3328): the second gets the heading, the
// first the opposite heading (+0x8000), both the midpoint (+512, +516), the flag bits 322 in their word +480 and
// the other player's byte +12 in their word +500. Before that, each gets an action request by its team's s8 +192
// (the team of the player's side byte +14): 0C139B90 with 14 when it is set - for the first player only when it is
// exactly 1 - otherwise 0C139B00 with 12, both with 7.
void pair_for_duel(uint32_t first, uint32_t second, ContextPointer context) {
    constexpr uint32_t kSetActionRequest = 0x0C0B5A5A;   // ball_set_action_request(owner, table, a, b)
    constexpr uint32_t kObjects = 196;                   // controller: 26 pointers to the match objects
    constexpr uint32_t kTeams = 76;                      // controller: a pointer per side
    constexpr uint32_t kObjectSlotRecord = 3328, kObjectX = 1136, kObjectZ = 1144;
    constexpr uint32_t kObjectByte12 = 12, kObjectSide = 14;
    constexpr uint32_t kTeamMode = 192;                  // team: s8
    constexpr uint32_t kSetTable = 0x0C139B90, kClearTable = 0x0C139B00;
    constexpr uint32_t kSetArgument = 14, kClearArgument = 12, kRequestArgument = 7;
    constexpr uint32_t kSlotFlags = 480, kSlotPartnerByte = 500, kSlotMidX = 512, kSlotMidZ = 516;
    constexpr uint32_t kSlotHeading = 520;
    constexpr uint32_t kDuelFlags = 322;
    constexpr uint32_t kHalfTurn = 32768;
    constexpr float kHalf = 0.5f;
    // Saved r9..r13, fr12..fr15, pr and 12 bytes of locals.
    GuestFrame frame(52);
    const uint32_t secondObject = load<uint32_t>(context.address + kObjects + 4 * second);
    const uint32_t firstObject = load<uint32_t>(context.address + kObjects + 4 * first);
    const uint32_t firstSlot = load<uint32_t>(firstObject + kObjectSlotRecord);
    const uint32_t secondSlot = load<uint32_t>(secondObject + kObjectSlotRecord);
    const float firstX = load<float>(firstObject + kObjectX), secondX = load<float>(secondObject + kObjectX);
    const float firstZ = load<float>(firstObject + kObjectZ), secondZ = load<float>(secondObject + kObjectZ);
    const float midX = (firstX + secondX) * kHalf;
    const float midZ = (firstZ + secondZ) * kHalf;
    const int32_t heading = static_cast<int16_t>(context_angle(context, firstX - secondX, firstZ - secondZ));
    const uint16_t opposite = static_cast<uint16_t>(static_cast<uint32_t>(heading) + kHalfTurn);
    const auto team_mode = [&](uint32_t object) {
        const int32_t side = load<int8_t>(object + kObjectSide);
        return load<int8_t>(load<uint32_t>(context.address + kTeams + 4 * static_cast<uint32_t>(side)) + kTeamMode);
    };
    if (team_mode(secondObject) == 0) {
        call_game(kSetActionRequest, secondSlot, kClearTable, kClearArgument, kRequestArgument);
    } else {
        call_game(kSetActionRequest, secondSlot, kSetTable, kSetArgument, kRequestArgument);
    }
    if (team_mode(firstObject) == 1) {
        call_game(kSetActionRequest, firstSlot, kSetTable, kSetArgument, kRequestArgument);
    } else {
        call_game(kSetActionRequest, firstSlot, kClearTable, kClearArgument, kRequestArgument);
    }
    const auto place = [&](uint32_t slot, uint32_t slotHeading, uint32_t partner) {
        store<uint32_t>(slot + kSlotHeading, slotHeading);
        store<float>(slot + kSlotMidX, midX);
        store<float>(slot + kSlotMidZ, midZ);
        store<uint32_t>(slot + kSlotFlags, load<uint32_t>(slot + kSlotFlags) | kDuelFlags);
        store<int32_t>(slot + kSlotPartnerByte, load<int8_t>(partner + kObjectByte12));
    };
    place(secondSlot, static_cast<uint16_t>(heading), firstObject);
    place(firstSlot, opposite, secondObject);
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C104F60, team_dispatch_by_mode, game::match::team_dispatch_by_mode)
VS2_GAME_FUNCTION(0x0C0B7B92, ball_request_indexed_action, game::match::request_indexed_action)
VS2_GAME_FUNCTION(0x0C0B7F66, match_pair_for_duel, game::match::pair_for_duel)
