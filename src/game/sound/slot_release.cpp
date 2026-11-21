// Releasing the sound records held by one side of the HUD banners.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {

// release_side_records @0C115CA8: `side` (0 or 1) selects one of two pairs of sound-record handles in the loaded
// asset block (+128/+136 and +132/+140). When the pair's selector (+248 or +252) is not negative, its slot-table
// entries are cleared (snd_slots_release), the two records are freed through asset_free_entry and their handles
// forgotten. Afterwards the 11 words that the context object's pointer table (+196) holds for that side are zeroed
// through the pointers they contain. A negative selector leaves everything untouched.
void release_side_records(ContextPointer context, uint32_t side) {
    constexpr uint32_t kLoadedAssets = 0x0C2D8198;
    constexpr uint32_t kFirstRecord = 128, kSecondRecord = 136, kFirstSelector = 248;      // side 0
    constexpr uint32_t kThirdRecord = 132, kFourthRecord = 140, kSecondSelector = 252;     // side 1
    constexpr uint32_t kSideOneMode = 0x0C1A0918;          // word handed to the slot release for side 1
    constexpr uint32_t kReleaseSlots = 0x0C115E44;         // snd_slots_release(first, second, selector, mode)
    constexpr uint32_t kFreeEntry = 0x0C1238B2;            // asset_free_entry(record)
    constexpr uint32_t kPointerTable = 196, kWordsPerSide = 11;
    constexpr uint32_t kFrameBytes = 5 * 4 + 4 + 4 + 4;    // five saved registers, return address, MACL, a local
    GuestFrame frame(kFrameBytes);

    const auto release_pair = [&](uint32_t first_offset, uint32_t second_offset, uint32_t selector_offset,
                                  uint32_t mode) {
        const int32_t selector = load<int32_t>(kLoadedAssets + selector_offset);
        if (selector < 0) return false;
        const uint32_t first = load<uint32_t>(kLoadedAssets + first_offset);
        const uint32_t second = load<uint32_t>(kLoadedAssets + second_offset);
        call_game<uint32_t>(kReleaseSlots, first, second, static_cast<uint32_t>(selector), mode);
        if (first != 0) {
            call_game<uint32_t>(kFreeEntry, first);
            store<uint32_t>(kLoadedAssets + first_offset, 0);
        }
        if (second != 0) {
            call_game<uint32_t>(kFreeEntry, second);
            store<uint32_t>(kLoadedAssets + second_offset, 0);
        }
        return true;
    };

    if (side == 0) {
        if (!release_pair(kFirstRecord, kSecondRecord, kFirstSelector, 0)) return;
    } else {
        // Side 1 passes the mode word at kSideOneMode (side 0 passes 0).
        if (!release_pair(kThirdRecord, kFourthRecord, kSecondSelector, load<uint32_t>(kSideOneMode))) return;
    }

    // Zero the word each of the side's pointers refers to. The original counts with signed compares on the wrapped
    // 32-bit product, so a huge `side` can skip the loop; that is mirrored.
    const int32_t first_word = static_cast<int32_t>(side * kWordsPerSide);
    const int32_t end_word = static_cast<int32_t>(static_cast<uint32_t>(first_word) + kWordsPerSide);
    if (first_word >= end_word) return;
    uint32_t offset = static_cast<uint32_t>(first_word) << 2;
    int32_t word = first_word;
    do {
        ++word;
        store<uint32_t>(load<uint32_t>(context.address + kPointerTable + offset), 0);
        offset += 4;
    } while (word < end_word);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C115CA8, snd_release_slots, game::sound::release_side_records)
