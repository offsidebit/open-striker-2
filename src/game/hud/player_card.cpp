// The player card's two 16-colour palettes (entries 992..1023), uploaded
// either as they are or faded towards white.
//
// The card's palettes come from the table at 0C19A0C0: two pointers per card
// (8 bytes), chosen by the card record's first byte. Colours are 4:4:4 in a
// halfword (red in bits 8..11).
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/match_record.h"

namespace vs2::game::hud {
namespace {

constexpr uint32_t kUploadPalette = 0x0C114E7A;   // pal_load_entries_clamped(first entry, colours, count)
constexpr uint32_t kCardPalettes = 0x0C19A0C0;    // two palette pointers per card
constexpr uint32_t kFirstEntry = 992;
constexpr uint32_t kColours = 16;

// One 4:4:4 colour blended towards white: each channel becomes
// (channel * (256 - weight) + 15 * weight) / 256 through the game's integer
// division; the three divisions are made in channel order.
uint16_t fade_colour(int32_t colour, int32_t weight) {
    constexpr int32_t kFull = 256, kWhite = 15;
    const int32_t keep = kFull - weight;
    const int32_t white = weight * kWhite;
    const int32_t red = game_div(((colour & 0xF00) >> 8) * keep + white, kFull);
    const int32_t green = game_div(((colour & 0xF0) >> 4) * keep + white, kFull);
    const int32_t blue = game_div((colour & 0xF) * keep + white, kFull);
    return static_cast<uint16_t>(((red << 8) & 0xF00) + ((green << 4) & 0xF0) + (blue & 0xF));
}

}  // namespace

// hud_upload_card_palettes (hud_upload_card_palettes): uploads the card's two palettes.
// While bit 0x20 of the match record's words at +0x40/+0x64 is set (and the
// word at 0C2855CC is clear) both are faded first, into a local copy: colour
// i by the weight table at 0C17AA4C plus the card's fade (word +0x14 / 8, at
// most 192), kept within 0..256.
void upload_card_palettes(ContextPointer context, uint32_t card) {
    constexpr uint32_t kOverride = 0x0C2855CC;
    constexpr uint32_t kRecordFlagsA = 0x40, kRecordFlagsB = 0x64, kFadeFlag = 0x20;
    constexpr uint32_t kCardFade = 0x14;
    constexpr uint32_t kWeights = 0x0C17AA4C;     // s16 per colour
    constexpr int32_t kMaxFade = 192, kFull = 256;
    constexpr uint32_t kLocalPalettes = 20;       // the faded copy in the frame: 2 x 16 halfwords
    const SavedMacl savedMacl;
    // Six saved registers, pr, MACL and 84 bytes of locals.
    GuestFrame frame(116);

    bool fade = false;
    if (load<uint32_t>(kOverride) == 0) {
        const uint32_t record = match::MatchRecord(context).address();
        fade = ((load<uint32_t>(record + kRecordFlagsA) | load<uint32_t>(record + kRecordFlagsB)) & kFadeFlag) ==
               kFadeFlag;
    }
    const uint32_t palettes = kCardPalettes + 8 * load<uint8_t>(card);
    if (!fade) {
        call_game(kUploadPalette, kFirstEntry, load<uint32_t>(palettes), kColours);
        call_game(kUploadPalette, kFirstEntry + kColours, load<uint32_t>(palettes + 4), kColours);
        return;
    }

    const uint32_t first = load<uint32_t>(palettes), second = load<uint32_t>(palettes + 4);
    int32_t cardFade = static_cast<int32_t>(load<uint32_t>(card + kCardFade) >> 3);
    if (cardFade > kMaxFade) cardFade = kMaxFade;
    for (uint32_t i = 0; i < kColours; ++i) {
        int32_t weight = load<int16_t>(kWeights + 2 * i) + cardFade;
        if (weight < 0) weight = 0;
        if (weight > kFull) weight = kFull;
        store<uint16_t>(frame[kLocalPalettes] + 2 * i, fade_colour(load<int16_t>(first + 2 * i), weight));
        store<uint16_t>(frame[kLocalPalettes] + 2 * (kColours + i), fade_colour(load<int16_t>(second + 2 * i), weight));
    }
    call_game(kUploadPalette, kFirstEntry, frame[kLocalPalettes], 2 * kColours);
}

}  // namespace vs2::game::hud

VS2_GAME_FUNCTION(0x0C0FCEA8, hud_upload_card_palettes, game::hud::upload_card_palettes)
