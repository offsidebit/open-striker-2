// hud_release_banner_slots (0C116354): releases the banner slots +0x9C and +0xA0 of the HUD asset block, then loads
// banner `banner` into them with three codes (signed bytes of the banner set, see hud_load_banner_set). Each slot
// gets its entry handle, its count from the banner's row of 0C17F8DC (three words, -1: the slot is not used), a
// banner asset loaded into the entry and a code asset (from the banner's code table, by the code) loaded into the
// data buffer; it is bound and its range inserted into the slot table (the last one as a tail call).
//
// Banner 2 is laid out differently: its first count fills slot +0xA0 with asset 299 and the range count of its
// second row word, its second fills slot +0x9C with asset 298, and its third fills slot +0xAC with asset 300.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kReleaseSlots = 0x0C116178;   // hud_release_banner_slots_0x9c_0xa0()
constexpr uint32_t kInsertRange = 0x0C1168AC;    // slot_table_insert_range(entry, count)
constexpr uint32_t kAssetLoad = 0x0C122F6C;      // asset_load(id, destination)
constexpr uint32_t kAssetBindBlock = 0x0C1237C0; // asset_bind_block(entry, data, size)

constexpr uint32_t kFrameBytes = 52;             // r8..r13, pr and 24 bytes of locals

constexpr uint32_t kHudAssets = 0x0C2D8198;      // block of asset entry handles
constexpr uint32_t kAssetData = kHudAssets + 208;    // word: where the code assets are loaded
constexpr uint32_t kEntry9C = kHudAssets + 156, kCount9C = kHudAssets + 256;
constexpr uint32_t kEntryA0 = kHudAssets + 160, kCountA0 = kHudAssets + 260;
constexpr uint32_t kEntryAC = kHudAssets + 172, kCountAC = kHudAssets + 264;
// 16-bit sizes, by the order the slots are bound in (not by slot).
constexpr uint32_t kFirstSize = kHudAssets + 232, kSecondSize = kHudAssets + 234, kThirdSize = kHudAssets + 236;

constexpr uint32_t kHandle9C = 0x0C1A27C8, kHandleA0 = 0x0C1A27CC, kHandleAC = 0x0C1A27D0;   // entry handles
constexpr uint32_t kCounts = 0x0C17F8DC;         // per banner: three range counts (12 bytes), -1 when unused
constexpr uint32_t kBannerAssets = 0x0C17F80C;   // per banner: the asset ids of its two slots (12-byte stride)
constexpr uint32_t kCodeTables = 0x0C1A18B4;     // per banner: address of its table of code asset ids
constexpr uint32_t kRowBytes = 12;
constexpr uint32_t kUnused = 0xFFFFFFFF;

constexpr uint32_t kSpecialBanner = 2;
constexpr int32_t kSpecialAssetA0 = 299, kSpecialAsset9C = 298, kSpecialAssetAC = 300;

uint32_t code_asset(uint32_t codes, uint32_t code) { return load<uint32_t>(codes + 4 * code); }

void bind(uint32_t entry, uint32_t size) {
    call_game(kAssetBindBlock, load<uint32_t>(entry), load<uint32_t>(kAssetData), size);
}

}  // namespace

void load_banner_codes(uint32_t banner, uint32_t codeA, uint32_t codeB, uint32_t codeC) {
    const uint32_t row = kCounts + kRowBytes * banner;
    const uint32_t codeTable = kCodeTables + 4 * banner;
    uint32_t tailEntry = 0, tailCount = 0;   // the range the original inserts as its tail call
    {
        const GuestFrame frame(kFrameBytes);
        call_game(kReleaseSlots);
        if (banner != kSpecialBanner) {
            if (load<uint32_t>(row) != kUnused) {
                const uint32_t codes = load<uint32_t>(codeTable);
                const uint32_t size = load<uint16_t>(kFirstSize);
                store<uint32_t>(kEntry9C, load<uint32_t>(kHandle9C));
                store<uint32_t>(kCount9C, load<uint32_t>(row));
                call_game(kAssetLoad, load<uint32_t>(kBannerAssets + kRowBytes * banner), load<uint32_t>(kEntry9C));
                call_game(kAssetLoad, code_asset(codes, codeA), load<uint32_t>(kAssetData));
                bind(kEntry9C, size);
                call_game(kInsertRange, load<uint32_t>(kEntry9C), load<uint32_t>(row));
            }
            if (load<uint32_t>(row + 4) == kUnused) return;
            const uint32_t codes = load<uint32_t>(codeTable);
            const uint32_t size = load<uint16_t>(kSecondSize);
            store<uint32_t>(kEntryA0, load<uint32_t>(kHandleA0));
            store<uint32_t>(kCountA0, load<uint32_t>(row + 4));
            call_game(kAssetLoad, load<uint32_t>(kBannerAssets + 4 + kRowBytes * banner), load<uint32_t>(kEntryA0));
            call_game(kAssetLoad, code_asset(codes, codeB), load<uint32_t>(kAssetData));
            bind(kEntryA0, size);
            tailEntry = kEntryA0, tailCount = row + 4;
        } else {
            if (load<uint32_t>(row) != kUnused) {
                const uint32_t codes = load<uint32_t>(codeTable);
                const uint32_t size = load<uint16_t>(kFirstSize);
                store<uint32_t>(kEntryA0, load<uint32_t>(kHandleA0));
                store<uint32_t>(kCountA0, load<uint32_t>(row));
                call_game(kAssetLoad, code_asset(codes, codeB), load<uint32_t>(kAssetData));
                call_game(kAssetLoad, kSpecialAssetA0, load<uint32_t>(kEntryA0));
                bind(kEntryA0, size);
                // The count stored is the row's first word, the range inserted uses its second (as the original).
                call_game(kInsertRange, load<uint32_t>(kEntryA0), load<uint32_t>(row + 4));
            }
            if (load<uint32_t>(row + 4) != kUnused) {
                const uint32_t codes = load<uint32_t>(codeTable);
                const uint32_t size = load<uint16_t>(kSecondSize);
                store<uint32_t>(kEntry9C, load<uint32_t>(kHandle9C));
                store<uint32_t>(kCount9C, load<uint32_t>(row));
                call_game(kAssetLoad, code_asset(codes, codeA), load<uint32_t>(kAssetData));
                call_game(kAssetLoad, kSpecialAsset9C, load<uint32_t>(kEntry9C));
                bind(kEntry9C, size);
                call_game(kInsertRange, load<uint32_t>(kEntry9C), load<uint32_t>(row));
            }
            if (load<uint32_t>(row + 8) == kUnused) return;
            const uint32_t codes = load<uint32_t>(codeTable);
            const uint32_t size = load<uint16_t>(kThirdSize);
            store<uint32_t>(kEntryAC, load<uint32_t>(kHandleAC));
            store<uint32_t>(kCountAC, load<uint32_t>(row + 8));
            call_game(kAssetLoad, code_asset(codes, codeC), load<uint32_t>(kAssetData));
            call_game(kAssetLoad, kSpecialAssetAC, load<uint32_t>(kEntryAC));
            bind(kEntryAC, size);
            tailEntry = kEntryAC, tailCount = row + 8;
        }
    }
    tail_call_game(kInsertRange, load<uint32_t>(tailEntry), load<uint32_t>(tailCount));
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C116354, hud_release_banner_slots, game::hud::load_banner_codes)
