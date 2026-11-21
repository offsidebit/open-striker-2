// Setting up a player's appearance from the game's tables. Each player record holds four 38-byte parts at +3332 (19
// halfword slots each; slot 1 is the part's id), a 2-bit clip value (+17), a clip byte (+18), a scale (+3488) and 23
// float triples (+3492) copied from a body record. The tables are indexed by the player's pose byte (+16) and style
// byte (+13); a second set of tables is used for the side that is not the mode record's side when a game-wide flag is
// set. Meanings are partly guessed and named neutrally.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSpecialClip = 0x0C0FEFCA;  // sub_0c0fefca(team record, style, 0) -> clip index

// Saved r8..r13, pr and MACL, plus 24 bytes of locals.
constexpr uint32_t kFrameBytes = 6 * 4 + 4 + 4 + 24;

// The match context (r14).
constexpr uint32_t kCtxPair = 12;          // pointer: record with a (pose, side) pair at +34/+35 and per-side words
constexpr uint32_t kCtxModeRecord = 52;    // pointer: s16 kind at +4, side word at +84
constexpr uint32_t kCtxTeams = 76;         // team record per side
constexpr uint32_t kModeKind = 4;
constexpr uint32_t kModeSide = 84;
constexpr uint32_t kPairPose = 34, kPairSide = 35;  // bytes
constexpr uint32_t kPairSideWords = 68;   // word per side (36-byte stride): 1 selects the pose-18 ids
constexpr uint32_t kPairSideStride = 36;

// The player record.
constexpr uint32_t kPlayerStyle = 13;      // s8
constexpr uint32_t kPlayerSide = 14;       // s8
constexpr uint32_t kPlayerPose = 16;       // s8
constexpr uint32_t kPlayerClipBits = 17;   // byte
constexpr uint32_t kPlayerClipByte = 18;   // byte
constexpr uint32_t kPlayerParts = 3332;    // four 38-byte parts
constexpr uint32_t kPartCount = 4, kPartSize = 38, kPartSlots = 19;
constexpr uint32_t kPlayerScale = 3488;    // float
constexpr uint32_t kPlayerTriples = 3492;  // 23 float triples
constexpr uint32_t kTriplesBytes = 276;

// Slots of a part (byte offsets inside it).
constexpr uint32_t kSlotId = 2;            // slot 1
constexpr uint32_t kSlotA = 32, kSlotB = 34, kSlotC = 36;  // slots 16, 17, 18

// Game-wide words.
constexpr uint32_t kAlternateFlag = 0x0C1A0918;   // non-zero: the other side uses the alternate tables
constexpr uint32_t kAppearanceMode = 0x0C2855CC;  // 1 selects the per-style tables
constexpr uint32_t kSideRoleWords = 0x0C2C023C;   // word per side: 1 remaps the styles of pose 37

// Tables (a word per pose, then rows).
constexpr uint32_t kClipTables = 0x0C1651BC, kClipTablesAlt = 0x0C1621EC;  // 14-byte clip rows per clip index
constexpr uint32_t kClipRowSize = 14;
constexpr uint32_t kClipBitsOffset = 0, kClipIdA = 4, kClipIdB = 6, kClipIdC = 8, kClipByteOffset = 10,
                   kClipAnimRow = 12;
constexpr uint32_t kAnimTables = 0x0C193A50, kAnimTablesAlt = 0x0C193AE8;  // 128-byte rows: 4 x 16 halfwords
constexpr uint32_t kAnimRowShift = 7;
constexpr uint32_t kAnimPartStride = 32;
constexpr uint32_t kBodyRecords = 0x0C163668;      // record per clip value
constexpr uint32_t kBodyRecordsStyle = 0x0C194404;  // record per style (appearance mode 1, matching pair)
constexpr uint32_t kBodyScale = 280;               // float in a body record
// 56-byte rows per pose of halfword pairs (+0 and +28) per style.
constexpr uint32_t kSlotTableA = 0x0C1411C0, kSlotTableAAlt = 0x0C142AB0;
constexpr uint32_t kSlotTableB = 0x0C141A10, kSlotTableBAlt = 0x0C143300;
constexpr uint32_t kSlotTableC = 0x0C142260, kSlotTableCAlt = 0x0C143B50;
constexpr uint32_t kSlotRowSize = 56, kSlotSecond = 28;
constexpr uint32_t kPose18IdsA = 0x0C163734, kPose18IdsB = 0x0C16374A;  // s16 per style
constexpr int16_t kPose18IdC = 8057;
// Per-style 22-byte rows of the slots written for the matching pair.
constexpr uint32_t kPairRows = 0x0C15EF30, kPairRowsStyle = 0x0C1943D8;

constexpr int32_t kPoseSpecial = 37;
constexpr int32_t kPoseIds = 18;
constexpr int16_t kModeKindPlain = 6;
constexpr int16_t kUnset = -1;

uint32_t part_slot(uint32_t player, uint32_t part, uint32_t offset) {
    return player + kPlayerParts + part * kPartSize + offset;
}

}  // namespace

// Fills the player's clip value and byte, scale, body triples and the four parts from the
// tables of its pose and style. For the player that matches the pair record (+34 pose, +35 side) the clip bits are
// cleared and, at the end, every part slot is reset to -1 and eleven slots are refilled from the pair row of its
// style.
void setup_player_parts(uint32_t player, ContextPointer context) {
    const SavedMacl savedMacl;  // the original saves MACL around its multiplications and its call

    const int32_t side = load<int8_t>(player + kPlayerSide);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * side);
    int32_t style = load<int8_t>(player + kPlayerStyle);
    const int32_t pose = load<int8_t>(player + kPlayerPose);
    const uint32_t modeSide = load<uint32_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeSide);
    const bool alternate = (static_cast<uint32_t>(side) ^ modeSide) == 1 && load<uint32_t>(kAlternateFlag) != 0;
    const uint32_t poseOffset = static_cast<uint32_t>(pose) * 4;
    const uint32_t clipRows = load<uint32_t>((alternate ? kClipTablesAlt : kClipTables) + poseOffset);

    int32_t clip;
    if (pose == kPoseSpecial) {
        const GuestFrame frame(kFrameBytes);
        clip = call_game<int32_t>(kSpecialClip, team, static_cast<int32_t>(load<int8_t>(player + kPlayerStyle)), 0);
    } else {
        clip = load<int8_t>(player + kPlayerStyle);
    }
    const uint32_t clipRow = clipRows + kClipRowSize * static_cast<uint32_t>(clip);

    const int16_t modeKind = load<int16_t>(load<uint32_t>(context.address + kCtxModeRecord) + kModeKind);
    if (modeKind == kModeKindPlain && pose != kPoseSpecial) {
        store<uint8_t>(player + kPlayerClipBits, 0);
    } else {
        store<uint8_t>(player + kPlayerClipBits, load<uint8_t>(clipRow + kClipBitsOffset) & 3);
    }

    const uint32_t pair = load<uint32_t>(context.address + kCtxPair);
    const bool pairMatch =
        static_cast<int32_t>(load<uint8_t>(pair + kPairSide)) == load<int8_t>(player + kPlayerSide) &&
        static_cast<int32_t>(load<uint8_t>(pair + kPairPose)) == pose;
    if (pairMatch) store<uint8_t>(player + kPlayerClipBits, 0);
    store<int8_t>(player + kPlayerClipByte, load<int8_t>(clipRow + kClipByteOffset));

    // Scale and body triples.
    uint32_t body;
    if (pairMatch && load<uint32_t>(kAppearanceMode) == 1) {
        body = load<uint32_t>(kBodyRecordsStyle + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerStyle)));
    } else {
        body = load<uint32_t>(kBodyRecords + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerClipBits)));
    }
    store<uint32_t>(player + kPlayerScale, load<uint32_t>(body + kBodyScale));
    for (uint32_t offset = 0; offset < kTriplesBytes; offset += 12) {
        for (uint32_t k = 0; k < 12; k += 4) {
            store<uint32_t>(player + kPlayerTriples + offset + k, load<uint32_t>(body + offset + k));
        }
    }

    // Slots 0..15 of the four parts from the animation row the clip row selects.
    const uint32_t animRows = load<uint32_t>((alternate ? kAnimTablesAlt : kAnimTables) + poseOffset);
    const uint32_t anims =
        animRows + (static_cast<uint32_t>(load<int8_t>(clipRow + kClipAnimRow)) << kAnimRowShift);
    for (uint32_t offset = 0; offset < 32; offset += 2) {
        for (uint32_t part = 0; part < kPartCount; ++part) {
            store<int16_t>(part_slot(player, part, offset), load<int16_t>(anims + part * kAnimPartStride + offset));
        }
    }

    // Part ids: from the clip row, or for pose 18 on a side whose pair word is 1 from the per-style id tables.
    int16_t idA = load<int16_t>(clipRow + kClipIdA);
    int16_t idB = load<int16_t>(clipRow + kClipIdB);
    int16_t idC = load<int16_t>(clipRow + kClipIdC);
    if (pose == kPoseIds) {
        const uint32_t sideWord = load<uint32_t>(context.address + kCtxPair) + kPairSideWords +
                                  kPairSideStride * static_cast<uint32_t>(load<int8_t>(player + kPlayerSide));
        if (load<uint32_t>(sideWord) == 1) {
            const uint32_t styleOffset = 2 * static_cast<uint32_t>(load<int8_t>(player + kPlayerStyle));
            idC = kPose18IdC;
            idA = load<int16_t>(kPose18IdsA + styleOffset);
            idB = load<int16_t>(kPose18IdsB + styleOffset);
        }
    }
    store<int16_t>(part_slot(player, 1, kSlotId), idA);
    store<int16_t>(part_slot(player, 0, kSlotId), idA);
    store<int16_t>(part_slot(player, 2, kSlotId), idB);
    store<int16_t>(part_slot(player, 3, kSlotId), idC == kUnset ? idB : idC);

    // Pose 37 on a side whose role word is 1 maps styles 0, 4 and 10 to 11, 13 and 12.
    if (pose == kPoseSpecial && load<uint32_t>(kSideRoleWords + 4 * static_cast<uint32_t>(
                                                   load<int8_t>(player + kPlayerSide))) == 1) {
        switch (load<int8_t>(player + kPlayerStyle)) {
            case 0: style = 11; break;
            case 4: style = 13; break;
            case 10: style = 12; break;
            default: break;
        }
    }
    // (The original tests pose 37 with a style above 10 here but reads the same entry on both paths.)
    const uint32_t slotOffset = kSlotRowSize * static_cast<uint32_t>(pose) + 2 * (static_cast<uint32_t>(style) & 0xFF);

    const uint32_t entryA = (alternate ? kSlotTableAAlt : kSlotTableA) + slotOffset;
    const int16_t firstA = load<int16_t>(entryA);
    const int16_t secondA = load<int16_t>(entryA + kSlotSecond);
    store<int16_t>(part_slot(player, 1, kSlotA), firstA);
    store<int16_t>(part_slot(player, 0, kSlotA), firstA);
    store<int16_t>(part_slot(player, 3, kSlotA), secondA);
    store<int16_t>(part_slot(player, 2, kSlotA), secondA);

    const uint32_t entryB = (alternate ? kSlotTableBAlt : kSlotTableB) + slotOffset;
    int16_t firstB = load<int16_t>(entryB);
    int16_t secondB = load<int16_t>(entryB + kSlotSecond);
    if (pose == kPoseSpecial && load<int8_t>(player + kPlayerStyle) == 0) {
        firstB = kUnset;
        secondB = kUnset;
    }
    store<int16_t>(part_slot(player, 1, kSlotB), firstB);
    store<int16_t>(part_slot(player, 0, kSlotB), firstB);
    store<int16_t>(part_slot(player, 2, kSlotB), secondB);
    store<int16_t>(part_slot(player, 3, kSlotB), kUnset);

    const uint32_t entryC = (alternate ? kSlotTableCAlt : kSlotTableC) + slotOffset;
    const int16_t firstC = load<int16_t>(entryC);
    const int16_t secondC = load<int16_t>(entryC + kSlotSecond);
    store<int16_t>(part_slot(player, 0, kSlotC), firstC);
    store<int16_t>(part_slot(player, 1, kSlotC), secondC);
    store<int16_t>(part_slot(player, 2, kSlotC), kUnset);
    store<int16_t>(part_slot(player, 3, kSlotC), kUnset);

    if (!pairMatch) return;

    for (uint32_t slot = 0; slot < kPartSlots; ++slot) {
        for (uint32_t part = 0; part < kPartCount; ++part) store<int16_t>(part_slot(player, part, 2 * slot), kUnset);
    }
    const uint32_t rows = load<uint32_t>(kAppearanceMode) == 1 ? kPairRowsStyle : kPairRows;
    const uint32_t row = load<uint32_t>(rows + 4 * static_cast<uint32_t>(load<int8_t>(player + kPlayerStyle)));
    // (part slot offset, row offset) pairs, in the original's order.
    constexpr uint32_t kPairCopies[][2] = {{2, 0},   {16, 2},  {4, 4},   {10, 6},  {18, 8},  {24, 10},
                                           {6, 12},  {12, 14}, {20, 16}, {26, 18}, {30, 20}};
    for (uint32_t part = 0; part < kPartCount; ++part) {
        for (const auto& copy : kPairCopies) {
            store<int16_t>(part_slot(player, part, copy[0]), load<int16_t>(row + copy[1]));
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0DFB14, player_setup_parts, game::player::setup_player_parts)
