// Reloading the team voice records of both sides: the four sound records held in the loaded asset block are freed
// and their slot-table entries cleared, then the records of the two teams now playing (or the chosen voice set of a
// side whose team is the selected one) are loaded, bound and registered again.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {

// match_release_snd_slots @0C115908: frees the four sound records (+128 .. +140 of the asset block 0C2D8198) and
// releases their slots; the destination buffers of the four records are taken from the handle words 0C1A091C..
// 0C1A0928. Unless a side has no team (-2): the two teams (s8 +8 of the side records, a team the same on both sides
// sets the shared word 0C1A0918), a side whose team is the one selected (+34, for side +35) takes voice set 39 or 38
// as the pending word says; each side's two records are picked from the tables at 0C17E2F0 and 0C17E4D0 (12 bytes per
// team: the base record and two variants chosen by the side's bytes +7 and +12), loaded, bound with the block's
// sizes (+218 .. +224) and their handles stored; then both sides' slots are registered, the teams recorded at +248 /
// +252 and the first word of all 22 players' records set to 1.
void reload_team_voice_records(ContextPointer context) {
    constexpr uint32_t kAssets = 0x0C2D8198;
    constexpr uint32_t kFreeEntry = 0x0C1238B2;      // asset_free_entry(record)
    constexpr uint32_t kReleaseSlots = 0x0C115E44;   // snd_slots_release(first, second, selector, mode)
    constexpr uint32_t kRegisterSlots = 0x0C115D8A;  // snd_slots_register(first, second, team, mode)
    constexpr uint32_t kAssetLoad = 0x0C122F6C;      // asset_load(entry, buffer)
    constexpr uint32_t kBindBlock = 0x0C1237C0;      // asset_bind_block(buffer, block, size)
    constexpr uint32_t kSharedMode = 0x0C1A0918;     // word: 1 when both sides have the same team
    constexpr uint32_t kHandles = 0x0C1A091C;        // four words: addresses of the records' handle words
    constexpr uint32_t kPendingWord = 0x0C2855CC;    // word: 1 = the second voice set
    constexpr uint32_t kChantTable = 0x0C17E2F0, kVoiceTable = 0x0C17E4D0;   // 12 bytes per team
    constexpr uint32_t kRecords = 128;               // four words: the sound records of both sides
    constexpr uint32_t kLoadBlock = 208;             // word: the block records are loaded into
    constexpr uint32_t kSizes = 218;                 // four s16: the records' sizes
    constexpr uint32_t kTeams = 248;                 // two words: the teams the records belong to
    constexpr uint32_t kContextPlayers = 196;
    constexpr int32_t kNoTeam = -2, kVoiceSetA = 38, kVoiceSetB = 39;
    constexpr uint32_t kNoEntry = 0xFFFFFFFF;
    GuestFrame frame(92);   // saved r8..r13, pr and 64 bytes of locals

    const uint32_t record = load<uint32_t>(context.address + 0x0C);
    const uint32_t firstMarkA = load<int8_t>(record + 36 + 7) == 1 ? 1 : 0;     // the side bytes +7 and +12
    const bool firstMarkB = load<int8_t>(record + 36 + 12) == 1;
    const uint32_t secondMarkA = load<int8_t>(record + 72 + 7) == 1 ? 1 : 0;
    const bool secondMarkB = load<int8_t>(record + 72 + 12) == 1;
    store<uint32_t>(kSharedMode, 0);
    uint32_t mode = 0;

    const uint32_t chantA = load<uint32_t>(kAssets + kRecords);
    const uint32_t chantB = load<uint32_t>(kAssets + kRecords + 4);
    const uint32_t block = load<uint32_t>(kAssets + kLoadBlock);
    const uint32_t voiceA = load<uint32_t>(kAssets + kRecords + 8);
    const uint32_t voiceB = load<uint32_t>(kAssets + kRecords + 12);
    if (chantA != 0) call_game(kFreeEntry, chantA);
    if (chantB != 0) call_game(kFreeEntry, chantB);
    if (voiceA != 0) call_game(kFreeEntry, voiceA);
    if (voiceB != 0) call_game(kFreeEntry, voiceB);
    if ((voiceA & chantA) != 0) {
        call_game(kReleaseSlots, chantA, voiceA, load<uint32_t>(kAssets + kTeams), 0u);
    }
    if ((chantB & voiceB) != 0) {
        call_game(kReleaseSlots, chantB, voiceB, load<uint32_t>(kAssets + kTeams + 4), load<uint32_t>(kSharedMode));
    }
    const uint32_t bufferChantA = load<uint32_t>(load<uint32_t>(kHandles));
    const uint32_t bufferChantB = load<uint32_t>(load<uint32_t>(kHandles + 4));
    const uint32_t bufferVoiceA = load<uint32_t>(load<uint32_t>(kHandles + 8));
    const uint32_t bufferVoiceB = load<uint32_t>(load<uint32_t>(kHandles + 12));

    const uint32_t current = load<uint32_t>(context.address + 0x0C);
    int32_t teamA = load<int8_t>(current + 36 + 8);
    int32_t teamB = load<int8_t>(current + 72 + 8);
    if (teamA == kNoTeam || teamB == kNoTeam) return;
    if (teamB == teamA) {
        mode = 1;
        store<uint32_t>(kSharedMode, 1);
    }
    if (load<int8_t>(load<uint32_t>(context.address + 0x0C) + 35) == 0 &&
        static_cast<uint32_t>(teamA) == load<uint8_t>(load<uint32_t>(context.address + 0x0C) + 34)) {
        mode = 0;
        store<uint32_t>(kSharedMode, 0);
        teamA = load<uint32_t>(kPendingWord) == 1 ? kVoiceSetB : kVoiceSetA;
    }
    const uint32_t again = load<uint32_t>(context.address + 0x0C);
    if (load<uint8_t>(again + 35) == 1 && static_cast<uint32_t>(teamB) == load<uint8_t>(again + 34)) {
        mode = 0;
        store<uint32_t>(kSharedMode, 0);
        teamB = load<uint32_t>(kPendingWord) == 1 ? kVoiceSetB : kVoiceSetA;
    }
    // Which variant each record takes: the chants by the side's byte +7, the voices by whether +7 and +12 differ.
    const uint32_t variantChantA = firstMarkA, variantVoiceA = (firstMarkA != 0) != firstMarkB ? 1 : 0;
    const uint32_t variantChantB = secondMarkA, variantVoiceB = (secondMarkA != 0) != secondMarkB ? 1 : 0;

    // One record: the base entry loaded into `buffer`, the variant into the load block, then both bound with the
    // record's size and the handle stored.
    const auto load_record = [&](uint32_t entry, uint32_t variant, uint32_t buffer, uint32_t index) {
        if (load<uint32_t>(entry) != kNoEntry) call_game(kAssetLoad, load<uint32_t>(entry), buffer);
        const uint32_t second = entry + 4 + 4 * variant;
        if (load<uint32_t>(second) != kNoEntry) call_game(kAssetLoad, load<uint32_t>(second), block);
        if (load<uint32_t>(entry) != kNoEntry) {
            const int16_t size = load<int16_t>(kAssets + kSizes + 2 * index);
            call_game(kBindBlock, buffer, block, static_cast<uint32_t>(static_cast<int32_t>(size)));
            store<uint32_t>(kAssets + kRecords + 4 * index, load<uint32_t>(load<uint32_t>(kHandles + 4 * index)));
        }
    };
    const uint32_t rowA = 12 * static_cast<uint32_t>(teamA), rowB = 12 * static_cast<uint32_t>(teamB);
    load_record(kChantTable + rowA, variantChantA, bufferChantA, 0);
    load_record(kChantTable + rowB, variantChantB, bufferChantB, 1);
    load_record(kVoiceTable + rowA, variantVoiceA, bufferVoiceA, 2);
    load_record(kVoiceTable + rowB, variantVoiceB, bufferVoiceB, 3);

    call_game(kRegisterSlots, bufferChantA, bufferVoiceA, static_cast<uint32_t>(teamA), 0u);
    call_game(kRegisterSlots, bufferChantB, bufferVoiceB, static_cast<uint32_t>(teamB), mode);
    store<uint32_t>(kAssets + kTeams, static_cast<uint32_t>(teamA));
    store<uint32_t>(kAssets + kTeams + 4, static_cast<uint32_t>(teamB));
    // A loop entered at its test: the safe point comes before every pass.
    for (uint32_t offset = 0; offset < 88; offset += 4) {
        loop_back_edge(0x0C115C86);
        store<uint32_t>(load<uint32_t>(context.address + kContextPlayers + offset), 1);
    }
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115908, match_release_snd_slots, game::sound::reload_team_voice_records)
