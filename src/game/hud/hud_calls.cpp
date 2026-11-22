// HUD routines that mostly hand work on to other game functions: sprite layer
// placement, banner release and the release of the HUD's asset entries.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kFreeSpritesAt = 0x0C12287C;   // sprite_layer_free_at_position(layer, x, y, frame)
constexpr uint32_t kAssetFreeEntry = 0x0C1238B2;
constexpr uint32_t kHudAssets = 0x0C2D8198;           // block of asset entry handles

// The banner slots of the asset block: an entry handle and its entry count.
constexpr uint32_t kClearRange = 0x0C116684;          // slot_table_clear_range(entry, count)
constexpr uint32_t kInsertRange = 0x0C1168AC;         // slot_table_insert_range(entry, count)
constexpr uint32_t kAssetLoad = 0x0C122F6C;           // asset_load(id, destination)
constexpr uint32_t kAssetLoadEntry = 0x0C1237C0;      // asset_bind_block(entry, data, size)
constexpr uint32_t kAssetData = kHudAssets + 208;     // word: where banner assets are loaded

// Releases the banner slot whose entry handle is at `entry` (count at
// `count`) when it is set: clears its slot range, frees it and forgets it.
void release_banner_slot(uint32_t entry, uint32_t count) {
    if (load<uint32_t>(entry) == 0) return;
    call_game(kClearRange, load<uint32_t>(entry), load<uint32_t>(count));
    call_game(kAssetFreeEntry, load<uint32_t>(entry));
    store<uint32_t>(entry, 0);
}

}  // namespace

// hud_place_default_sprite: places a sprite layer entry: the layer index comes from
// 0C122514 (plus 7), as layer type 0 / group 3 and the frame 19461.
void place_default_sprite() {
    constexpr uint32_t kLayerQuery = 0x0C122514;
    constexpr uint32_t kLayerOffset = 7, kGroup = 3, kFrame = 19461;
    uint32_t layer;
    {
        GuestFrame frame(4);    // saved pr
        layer = call_game<uint32_t>(kLayerQuery);
    }
    tail_call_game(kFreeSpritesAt, 0u, kGroup, layer + kLayerOffset, kFrame);
}

// hud_place_record_sprite: the same placement for a record: its sprite (+0x1C), two
// arguments (+0x08, +0x0C) and a frame picked from the table of 16-bit values
// that starts at the record, by its index (+0x10).
void place_record_sprite(uint32_t record) {
    constexpr uint32_t kSprite = 0x1C, kArgumentA = 0x08, kArgumentB = 0x0C, kFrameIndex = 0x10;
    const uint32_t frame = static_cast<uint32_t>(load<int16_t>(record + 2 * load<uint32_t>(record + kFrameIndex)));
    call_game(kFreeSpritesAt, load<uint32_t>(record + kSprite), load<uint32_t>(record + kArgumentA),
              load<uint32_t>(record + kArgumentB), frame);
}

// hud_reset_banners: resets the HUD banners: releases them all (for the object at
// +0x20 of the context), then releases both sets of sound channels.
void reset_banners(ContextPointer context) {
    constexpr uint32_t kBannerReleaseAll = 0x0C11696C, kReleaseSlots = 0x0C115CA8;
    constexpr uint32_t kBannerOwner = 0x20;
    {
        GuestFrame frame(4);    // saved pr
        call_game(kBannerReleaseAll, context, load<uint32_t>(context.address + kBannerOwner));
        call_game(kReleaseSlots, context, 0u);
    }
    tail_call_game(kReleaseSlots, context, 1u);
}

// hud_release_banner_slot_0x90: when the entry at +0x90 of the HUD asset block is set,
// clears its slot range (count taken from +0x114), frees it and forgets it.
void release_slot_a() {
    constexpr uint32_t kEntry = 144, kCount = 276, kClearRange = 0x0C116684;
    GuestFrame frame(8);    // saved r13 and pr
    if (load<uint32_t>(kHudAssets + kEntry) == 0) return;
    call_game(kClearRange, load<uint32_t>(kHudAssets + kEntry), load<uint32_t>(kHudAssets + kCount));
    call_game(kAssetFreeEntry, load<uint32_t>(kHudAssets + kEntry));
    store<uint32_t>(kHudAssets + kEntry, 0);
}

// hud_free_asset_entries_0xb0_0xb4: frees the entries at +0xB0 and +0xB4 of the block
// when they are set (the handles stay).
void release_slots_c() {
    constexpr uint32_t kEntryA = 176, kEntryB = 180;
    {
        GuestFrame frame(8);    // saved r13 and pr
        if (load<uint32_t>(kHudAssets + kEntryA) != 0) call_game(kAssetFreeEntry, load<uint32_t>(kHudAssets + kEntryA));
    }
    // The original frees the second entry with a jump, after popping its frame.
    if (load<uint32_t>(kHudAssets + kEntryB) != 0) call_game(kAssetFreeEntry, load<uint32_t>(kHudAssets + kEntryB));
}

// hud_entry_needs_display: 1 when the entry has to be shown. It does not need to be
// when none of the two sides' flag words has bit 0x100 or 0x40 set, the
// neighbouring entry's byte (+0x1E + (1 - side)) is not 38 and neither the word
// at +8 nor the word at +0x10 of the entry is 1.
int32_t entry_needs_display(ContextPointer context, uint32_t entry, uint32_t side) {
    constexpr uint32_t kMaskA = 256, kMaskB = 64;
    constexpr uint32_t kNeighbourBytes = 30, kWordA = 8, kWordB = 16;
    constexpr int8_t kHiddenCode = 38;
    const match::MatchRecord record(context);
    const uint32_t first = record.slot(0).flags(), second = record.slot(1).flags();
    if ((first & kMaskA) != 0 || (second & kMaskA) != 0 || (first & kMaskB) != 0 || (second & kMaskB) != 0) return 1;
    if (load<int8_t>(entry + kNeighbourBytes + (1 - side)) == kHiddenCode) return 1;
    if (load<int32_t>(entry + kWordA) == 1 || load<int32_t>(entry + kWordB) == 1) return 1;
    return 0;
}

// hud_release_banner_slots_0x94_0x98: releases the banner slots +0x94 and +0x98 of the
// asset block (counts at +0x10C and +0x110).
void release_slots_b() {
    GuestFrame frame(8);    // saved r13 and pr
    release_banner_slot(kHudAssets + 148, kHudAssets + 268);
    release_banner_slot(kHudAssets + 152, kHudAssets + 272);
}

// hud_release_banner_slots_0x9c_0xa0: releases the banner slots +0x9C and +0xA0 (counts at
// +0x100 and +0x104).
void release_slots_d() {
    GuestFrame frame(8);    // saved r13 and pr
    release_banner_slot(kHudAssets + 156, kHudAssets + 256);
    release_banner_slot(kHudAssets + 160, kHudAssets + 260);
}

// hud_banner_release_all: releases every banner slot (the last group as a
// tail call).
void banner_release_all() {
    constexpr uint32_t kReleaseSlotA = 0x0C1160D4, kReleaseSlotsB = 0x0C116100;
    constexpr uint32_t kReleaseSlotsC = 0x0C11614C, kReleaseSlotsD = 0x0C116178;
    {
        GuestFrame frame(4);    // saved pr
        call_game(kReleaseSlotA);
        call_game(kReleaseSlotsB);
        call_game(kReleaseSlotsC);
    }
    tail_call_game(kReleaseSlotsD);
}

// hud_banner_load_slot_0x90: loads banner `index` into slot +0x90: releases it, takes
// its entry handle from 0C1A27C4 and its count from the table 0C17F8A8, loads
// the banner's two assets (ids from 0C17F7A4, two per banner), sets up the
// entry and inserts its range into the slot table (a tail call).
void banner_load_a(uint32_t index) {
    constexpr uint32_t kReleaseSlotA = 0x0C1160D4;
    constexpr uint32_t kEntryHandle = 0x0C1A27C4;
    constexpr uint32_t kCounts = 0x0C17F8A8, kAssetIds = 0x0C17F7A4;
    constexpr uint32_t kEntry = kHudAssets + 144, kCount = kHudAssets + 276, kSize = kHudAssets + 226;
    const uint32_t count = kCounts + 4 * index;
    {
        GuestFrame frame(20);    // saved r13, pr and three locals
        call_game(kReleaseSlotA);
        store<uint32_t>(kEntry, load<uint32_t>(kEntryHandle));
        store<uint32_t>(kCount, load<uint32_t>(count));
        const uint32_t ids = kAssetIds + 8 * index;
        call_game(kAssetLoad, load<uint32_t>(ids), load<uint32_t>(kEntry));
        call_game(kAssetLoad, load<uint32_t>(ids + 4), load<uint32_t>(kAssetData));
        call_game(kAssetLoadEntry, load<uint32_t>(kEntry), load<uint32_t>(kAssetData),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kSize))));
    }
    tail_call_game(kInsertRange, load<uint32_t>(kEntry), load<uint32_t>(count));
}

// hud_banner_load_slots_0x94_0x98: loads banner `banner` into slots +0x94 and +0x98: each
// gets its entry handle (0C1A27AC, 0C1A27A8), its count (tables 0C17FB68,
// 0C17FB9C), the banner's asset (0C17FB00, 0C17FB34) and a data asset of the
// table 0C17FA60 (`dataA`, `dataB`), then its range is inserted (the second
// as a tail call). The entries' sizes come from +0xE4 and +0xE6 (16 bits).
void banner_load_b(uint32_t banner, uint32_t dataA, uint32_t dataB) {
    constexpr uint32_t kReleaseSlotsB = 0x0C116100;
    constexpr uint32_t kDataAssets = 0x0C17FA60;
    struct Slot {
        uint32_t entry, count, size, handle, counts, assets;
    };
    constexpr Slot kFirst = {kHudAssets + 148, kHudAssets + 268, kHudAssets + 228, 0x0C1A27AC, 0x0C17FB68, 0x0C17FB00};
    constexpr Slot kSecond = {kHudAssets + 152, kHudAssets + 272, kHudAssets + 230, 0x0C1A27A8, 0x0C17FB9C, 0x0C17FB34};
    const auto load_slot = [&](const Slot& slot, uint32_t size, uint32_t data) {
        store<uint32_t>(slot.entry, load<uint32_t>(slot.handle));
        store<uint32_t>(slot.count, load<uint32_t>(slot.counts + 4 * banner));
        call_game(kAssetLoad, load<uint32_t>(slot.assets + 4 * banner), load<uint32_t>(slot.entry));
        call_game(kAssetLoad, load<uint32_t>(kDataAssets + 4 * data), load<uint32_t>(kAssetData));
        call_game(kAssetLoadEntry, load<uint32_t>(slot.entry), load<uint32_t>(kAssetData), size);
    };
    {
        GuestFrame frame(36);    // saved r11..r13, pr and 20 bytes of locals
        const uint32_t firstSize = load<uint16_t>(kFirst.size);
        call_game(kReleaseSlotsB);
        load_slot(kFirst, firstSize, dataA);
        call_game(kInsertRange, load<uint32_t>(kFirst.entry), load<uint32_t>(kFirst.counts + 4 * banner));
        load_slot(kSecond, load<uint16_t>(kSecond.size), dataB);
    }
    tail_call_game(kInsertRange, load<uint32_t>(kSecond.entry), load<uint32_t>(kSecond.counts + 4 * banner));
}

// hud_banner_load_pair: loads the two banners `first` and `second` (asset ids
// from 0C17F9C0) as the data of slots +0xB0 and +0xB4, sizes from +0xEE and
// +0xF0, and inserts their ranges with the fixed counts 27521 and 28065 (the
// second as a tail call).
void banner_load_pair(uint32_t first, uint32_t second) {
    constexpr uint32_t kReleaseSlotsC = 0x0C11614C;
    constexpr uint32_t kAssetIds = 0x0C17F9C0;
    constexpr uint32_t kEntryA = kHudAssets + 176, kEntryB = kHudAssets + 180;
    constexpr uint32_t kSizeA = kHudAssets + 238, kSizeB = kHudAssets + 240;
    constexpr uint32_t kCountA = 27521, kCountB = 28065;
    const auto load_entry = [](uint32_t banner, uint32_t entry, uint32_t size) {
        call_game(kAssetLoad, load<uint32_t>(kAssetIds + 4 * banner), load<uint32_t>(kAssetData));
        call_game(kAssetLoadEntry, load<uint32_t>(entry), load<uint32_t>(kAssetData),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(size))));
    };
    {
        GuestFrame frame(16);    // saved r13, pr and the two banners
        call_game(kReleaseSlotsC);
        load_entry(first, kEntryA, kSizeA);
        call_game(kInsertRange, load<uint32_t>(kEntryA), kCountA);
        load_entry(second, kEntryB, kSizeB);
    }
    tail_call_game(kInsertRange, load<uint32_t>(kEntryB), kCountB);
}

// hud_load_assets @0C1166B8: points the two linked handles 0C320334 / 0C320338 at 0C375300 and 0C376120 (32-byte
// aligned), then loads and binds five blocks against the asset data word (+208). The first three blocks (handles
// from 0C1A27B8, 0C1A27BC, 0C1A27C0) load assets 447..449 into the block and 450..452 into the data, are bound with
// the offsets at +242/+244/+246 and fill the slot table from 28698, 28842 and 28866 (their counts re-read each
// step); each handle is then kept at +196, +200 and +204. The linked blocks load 592/593 and 594/595, are bound
// with the halfword at 0C1A2804 (plus 6 for the second) and fill slots 29060..29064 and 29065. Last, the handles
// from 0C1A27A0 / 0C1A27A4 are kept at +176 / +180 and asset 338 is loaded into both (the second load is a tail
// jump, from a shared tail the original branches into).
void load_assets() {
    constexpr uint32_t kSlotTableInsert = 0x0C1158B8;     // slot_table_insert(slot, descriptor)
    constexpr uint32_t kLinkedA = 0x0C320334, kLinkedB = 0x0C320338;
    constexpr uint32_t kLinkedAddressA = 0x0C375317, kLinkedAddressB = 0x0C376137, kAlignMask = 0xFFFFFFE0;
    constexpr uint32_t kLinkedOffsetSource = 0x0C1A2804;  // s16
    constexpr int32_t kSecondLinkedOffset = 6;
    constexpr uint32_t kBlockCount = 0x0C, kBlockDescriptors = 0x10;
    constexpr uint32_t kLinkedFirstSlot = 29060, kLinkedSlotEnd = 29065;
    constexpr uint32_t kLinkedBlockAssetA = 592, kLinkedDataAssetA = 593;
    constexpr uint32_t kLinkedBlockAssetB = 594, kLinkedDataAssetB = 595;
    struct Block {
        uint32_t handleSource, blockAsset, dataAsset, offset, firstSlot, keptAt;
    };
    constexpr Block kBlocks[] = {
        {0x0C1A27B8, 447, 450, kHudAssets + 242, 28698, kHudAssets + 196},
        {0x0C1A27BC, 448, 451, kHudAssets + 244, 28842, kHudAssets + 200},
        {0x0C1A27C0, 449, 452, kHudAssets + 246, 28866, kHudAssets + 204},
    };
    constexpr uint32_t kTailHandleA = 0x0C1A27A0, kTailHandleB = 0x0C1A27A4;
    constexpr uint32_t kTailEntryA = kHudAssets + 176, kTailEntryB = kHudAssets + 180;
    constexpr uint32_t kTailAsset = 338;
    const auto offset_word = [](uint32_t address) {
        return static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(address)));
    };
    {
        // Saved r8..r13, pr and the descriptor cursor.
        GuestFrame frame(32);
        const uint32_t data = load<uint32_t>(kAssetData);
        store<uint32_t>(kLinkedA, kLinkedAddressA & kAlignMask);
        store<uint32_t>(kLinkedB, kLinkedAddressB & kAlignMask);
        for (const Block& block : kBlocks) {
            const uint32_t handle = load<uint32_t>(block.handleSource);
            call_game(kAssetLoad, block.blockAsset, handle);
            call_game(kAssetLoad, block.dataAsset, data);
            call_game(kAssetLoadEntry, handle, data, offset_word(block.offset));
            uint32_t descriptor = load<uint32_t>(handle + kBlockDescriptors);
            for (int32_t slot = static_cast<int32_t>(block.firstSlot);
                 slot < static_cast<int32_t>(load<uint16_t>(handle + kBlockCount) + block.firstSlot); ++slot) {
                call_game(kSlotTableInsert, slot, load<uint32_t>(descriptor));
                descriptor += 4;
            }
            store<uint32_t>(block.keptAt, load<uint32_t>(block.handleSource));
        }

        const uint32_t linkedA = load<uint32_t>(kLinkedA);
        call_game(kAssetLoad, kLinkedBlockAssetA, linkedA);
        call_game(kAssetLoad, kLinkedDataAssetA, data);
        call_game(kAssetLoadEntry, linkedA, data, offset_word(kLinkedOffsetSource));
        uint32_t descriptor = load<uint32_t>(linkedA + kBlockDescriptors);
        for (uint32_t slot = kLinkedFirstSlot; slot < kLinkedSlotEnd; ++slot) {
            call_game(kSlotTableInsert, slot, load<uint32_t>(descriptor));
            descriptor += 4;
        }
        const uint32_t linkedB = load<uint32_t>(kLinkedB);
        call_game(kAssetLoad, kLinkedBlockAssetB, linkedB);
        call_game(kAssetLoad, kLinkedDataAssetB, data);
        call_game(kAssetLoadEntry, linkedB, data, offset_word(kLinkedOffsetSource) + kSecondLinkedOffset);
        call_game(kSlotTableInsert, kLinkedSlotEnd, load<uint32_t>(load<uint32_t>(linkedB + kBlockDescriptors)));
    }
    store<uint32_t>(kTailEntryA, load<uint32_t>(kTailHandleA));
    store<uint32_t>(kTailEntryB, load<uint32_t>(kTailHandleB));
    {
        // The shared tail's saved r13 and pr.
        GuestFrame frame(8);
        call_game(kAssetLoad, kTailAsset, load<uint32_t>(kTailEntryA));
    }
    tail_call_game(kAssetLoad, kTailAsset, load<uint32_t>(kTailEntryB));
}

// hud_load_banner_set: loads the banners described by the byte record `set`: banner
// +0 (hud_banner_load_slot_0x90), then the same banner with the two codes +5 and +6
// (hud_banner_load_slots_0x94_0x98, then the pair loader with the codes alone), and last
// banner +0 with the codes +2..+4 through 0C116354 (a tail call). While the
// match state's +8 is set or its mode is 8, the code of the side named by the
// match record's +35 (0: the first, 1: the second) becomes 38, or 39 while the
// word 0C2855CC is set.
void load_banner_set(uint32_t set, ContextPointer context) {
    constexpr uint32_t kLoadBannerCodes = 0x0C116354;   // sub_0c116354(banner, a, b, c)
    constexpr uint32_t kLoadBannerA = 0x0C1161E4;       // hud_banner_load_slot_0x90(banner)
    constexpr uint32_t kLoadBannerB = 0x0C11624A;       // hud_banner_load_slots_0x94_0x98(banner, first, second)
    constexpr uint32_t kLoadBannerPair = 0x0C116620;    // hud_banner_load_pair(first, second)
    constexpr uint32_t kBanner = 0, kCodes = 2, kFirstCode = 5, kSecondCode = 6;   // bytes of `set`
    constexpr uint32_t kStateWord8 = 0x08, kStateMode = 0x04;                     // s16 in the match state
    constexpr int32_t kOverrideMode = 8;
    constexpr uint32_t kAlternateWord = 0x0C2855CC;     // u32
    constexpr int32_t kOwnCode = 38, kOwnCodeAlternate = 39;
    const auto banner = [set] { return static_cast<uint32_t>(load<uint8_t>(set + kBanner)); };
    {
        GuestFrame frame(16);    // saved r11..r13 and pr
        int32_t first = load<int8_t>(set + kFirstCode);
        int32_t second = load<int8_t>(set + kSecondCode);
        call_game(kLoadBannerA, banner());
        const uint32_t state = match::MatchContext(context).match_state();
        if (load<int16_t>(state + kStateWord8) != 0 || load<int16_t>(state + kStateMode) == kOverrideMode) {
            const int32_t ownCode = load<uint32_t>(kAlternateWord) == 0 ? kOwnCode : kOwnCodeAlternate;
            if (match::MatchRecord(context).active_slot() == 0) first = ownCode;
            if (match::MatchRecord(context).active_slot() == 1) second = ownCode;
        }
        call_game(kLoadBannerB, banner(), first, second);
        call_game(kLoadBannerPair, first, second);
    }
    tail_call_game(kLoadBannerCodes, banner(), static_cast<int32_t>(load<int8_t>(set + kCodes)),
                   static_cast<int32_t>(load<int8_t>(set + kCodes + 1)),
                   static_cast<int32_t>(load<int8_t>(set + kCodes + 2)));
}

// hud_show_player_banner_pair: shows the player banner for the object at +0x20 of the
// context (hud_load_banner_set), then runs 0C115908 as a tail call.
void show_player_banner_pair(ContextPointer context) {
    constexpr uint32_t kLoadBannerSet = 0x0C1168E8, kAfterBanner = 0x0C115908;
    constexpr uint32_t kBannerOwner = 0x20;
    {
        GuestFrame frame(4);    // saved pr
        call_game(kLoadBannerSet, context, load<uint32_t>(context.address + kBannerOwner));
    }
    tail_call_game(kAfterBanner, context);
}

// hud_draw_team_scores: passes the match record's bytes +50 and +86, split
// into tens and units, to the empty stub 0C116C28 (at 6 and 52, two digits);
// the second call is a tail call.
void draw_team_scores(ContextPointer context) {
    constexpr uint32_t kScoreStub = 0x0C116C28;    // hud_team_score_digits_hook_noop(x, digits, tens, units)
    constexpr int32_t kBase = 10;
    constexpr uint32_t kDigits = 2, kFirstX = 6, kSecondX = 52;
    const auto score = [&](uint32_t offset) {
        return static_cast<int32_t>(static_cast<uint8_t>(load<int8_t>(match::MatchRecord(context).address() + offset)));
    };
    int32_t tens, units;
    {
        GuestFrame frame(16);    // saved r13, pr and 8 bytes of locals
        const int32_t first = score(50);
        units = game_mod(first, kBase);
        tens = game_div(first, kBase);
        call_game(kScoreStub, kFirstX, kDigits, tens, units);
        const int32_t second = score(86);
        units = game_mod(second, kBase);
        tens = game_div(second, kBase);
    }
    tail_call_game(kScoreStub, kSecondX, kDigits, tens, units);
}

namespace {

// The asset slot +128 of the block and its fixed slot-table range.
constexpr uint32_t kFixedEntry = kHudAssets + 128;
constexpr uint32_t kFixedEntryCount = 26611;

}  // namespace

// hud_load_fixed_entry: loads the fixed asset slot +128: takes its entry handle from 0C1A2790, loads asset 405 into it
// and asset 406 into the data word, sets up the entry with the size at 0C1A27E6 and inserts its 26611 entries into the
// slot table (a tail jump).
void load_fixed_entry() {
    constexpr uint32_t kEntryHandle = 0x0C1A2790;
    constexpr uint32_t kSize = 0x0C1A27E6;        // s16
    constexpr uint32_t kEntryAsset = 405, kDataAsset = 406;
    {
        GuestFrame frame(8);    // saved r13 and pr
        store<uint32_t>(kFixedEntry, load<uint32_t>(kEntryHandle));
        call_game(kAssetLoad, kEntryAsset, load<uint32_t>(kFixedEntry));
        call_game(kAssetLoad, kDataAsset, load<uint32_t>(kAssetData));
        call_game(kAssetLoadEntry, load<uint32_t>(kFixedEntry), load<uint32_t>(kAssetData),
                  static_cast<uint32_t>(static_cast<int32_t>(load<int16_t>(kSize))));
    }
    tail_call_game(kInsertRange, load<uint32_t>(kFixedEntry), kFixedEntryCount);
}

// hud_release_fixed_entry: releases the fixed asset slot +128 when it is loaded: clears its 26611 slot-table entries,
// frees it and forgets it.
void release_fixed_entry() {
    GuestFrame frame(8);    // saved r13 and pr
    if (load<uint32_t>(kFixedEntry) == 0) return;
    call_game(kClearRange, load<uint32_t>(kFixedEntry), kFixedEntryCount);
    call_game(kAssetFreeEntry, load<uint32_t>(kFixedEntry));
    store<uint32_t>(kFixedEntry, 0);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0EADE2, hud_place_default_sprite, game::hud::place_default_sprite)
VS2_GAME_FUNCTION(0x0C09C738, hud_place_record_sprite, game::hud::place_record_sprite)
VS2_GAME_FUNCTION(0x0C09A9AA, hud_reset_banners, game::hud::reset_banners)
VS2_GAME_FUNCTION(0x0C1160D4, hud_release_banner_slot_0x90, game::hud::release_slot_a)
VS2_GAME_FUNCTION(0x0C11614C, hud_free_asset_entries_0xb0_0xb4, game::hud::release_slots_c)
VS2_GAME_FUNCTION(0x0C1082DC, hud_entry_needs_display, game::hud::entry_needs_display)
VS2_GAME_FUNCTION(0x0C116100, hud_release_banner_slots_0x94_0x98, game::hud::release_slots_b)
VS2_GAME_FUNCTION(0x0C116178, hud_release_banner_slots_0x9c_0xa0, game::hud::release_slots_d)
VS2_GAME_FUNCTION(0x0C11696C, hud_banner_release_all, game::hud::banner_release_all)
VS2_GAME_FUNCTION(0x0C1161E4, hud_banner_load_slot_0x90, game::hud::banner_load_a)
VS2_GAME_FUNCTION(0x0C11624A, hud_banner_load_slots_0x94_0x98, game::hud::banner_load_b)
VS2_GAME_FUNCTION(0x0C116620, hud_banner_load_pair, game::hud::banner_load_pair)
VS2_GAME_FUNCTION(0x0C09A99C, hud_show_player_banner_pair, game::hud::show_player_banner_pair)
VS2_GAME_FUNCTION(0x0C1168E8, hud_load_banner_set, game::hud::load_banner_set)
VS2_GAME_FUNCTION(0x0C0AD314, hud_draw_team_scores, game::hud::draw_team_scores)
VS2_GAME_FUNCTION(0x0C1166B8, hud_load_assets, game::hud::load_assets)
VS2_GAME_FUNCTION(0x0C11697E, hud_load_fixed_entry, game::hud::load_fixed_entry)
VS2_GAME_FUNCTION(0x0C1169E0, hud_release_fixed_entry, game::hud::release_fixed_entry)
