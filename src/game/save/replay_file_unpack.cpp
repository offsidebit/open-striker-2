// The unpacker of the goal-replay file read from the memory card (0C118E16, the inverse of
// match_pack_fields_4164): a byte-pair LZ scheme with up to 18308 output bytes.
//
// The file holds, after a 120-byte head, three halfwords (+120: offset of the flag stream from +128, +122: number
// of flag bits, +124: number of back references), then from +128 the literal/code bytes. The flag stream (one bit per
// step, taken through the eight masks at 0C17FBDC) is followed by the high-bit stream of the references.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {

// Unpacks `file` into `out`. Steps run in rounds of eight (one flag byte each): a set flag - while references are
// left - copies (code & 7) + 2 bytes from the distance 4 * ((high bit << 5 | code >> 3) + 1) back in the output, plus
// one literal byte when the code's length is odd; a clear flag copies two literal bytes, unless the output already
// holds 18308 bytes, which ends the unpacking (also checked after each round).
void unpack_card_file(uint32_t out, uint32_t file) {
    constexpr uint32_t kFrameBytes = 28 + 2040;   // r8-r13, pr and 2040 bytes of locals
    constexpr uint32_t kHead = 120, kData = 128;
    constexpr uint32_t kMaskTable = 0x0C17FBDC, kMaskBytes = 8;
    constexpr uint32_t kOutputLimit = 18308;
    // Locals: halfwords/words at +0..+28, the masks at +32, the high bits at +40, the flags at +1040.
    constexpr uint32_t kScratch = 0, kStreamOffset = 4, kRound = 8, kReferencesLeft = 12, kHighEnd = 16;
    constexpr uint32_t kFlagByte = 20, kReferencesOn = 24, kMaskCursor = 28;
    constexpr uint32_t kMasks = 32, kHighBits = 40, kFlags = 1040;
    constexpr uint32_t kFlagLoop = 0x0C118E78, kHighLoop = 0x0C118E9C, kStepLoop = 0x0C118ED8;
    constexpr uint32_t kCopyLoop = 0x0C118F52, kRoundLoop = 0x0C118EB6;
    const GuestFrame frame(kFrameBytes);

    store<uint16_t>(frame[kStreamOffset], load<uint16_t>(file + kHead + 0));
    store<uint16_t>(frame[kScratch], load<uint16_t>(file + kHead + 2));
    store<uint16_t>(frame[kReferencesLeft], load<uint16_t>(file + kHead + 4));
    store<uint32_t>(frame[kRound], 0);
    store<uint32_t>(frame[kReferencesOn], 1);
    const uint32_t literals = file + kData;
    uint32_t stream = file + kData + load<uint16_t>(frame[kStreamOffset]);
    copy_bytes(frame[kMasks], kMaskTable, kMaskBytes);

    // The flag bytes, then the high-bit bytes, copied to the frame.
    const auto copy_stream = [&](uint32_t to, uint32_t bits, uint32_t loopHead) {
        const uint32_t count = (bits >> 3) + 1;
        for (uint32_t i = 0;;) {
            store<uint8_t>(to + i, load<uint8_t>(stream++));
            if (++i >= count) break;
            loop_back_edge(loopHead);
        }
    };
    copy_stream(frame[kFlags], load<uint16_t>(frame[kScratch]), kFlagLoop);
    copy_stream(frame[kHighBits], load<uint16_t>(frame[kReferencesLeft]), kHighLoop);
    store<uint32_t>(frame[kHighEnd], frame[kHighBits]);
    store<uint32_t>(frame[kMaskCursor], frame[kMasks]);

    uint32_t written = 0, literal = 0, highBit = 0;
    for (;;) {
        store<uint32_t>(frame[kFlagByte], frame[kFlags] + load<uint32_t>(frame[kRound]));
        for (uint32_t mask = load<uint32_t>(frame[kMaskCursor]); mask < load<uint32_t>(frame[kHighEnd]); ++mask) {
            loop_back_edge(kStepLoop);
            const bool reference = load<uint32_t>(frame[kReferencesOn]) != 0 &&
                                   (load<uint8_t>(load<uint32_t>(frame[kFlagByte])) & load<uint8_t>(mask)) != 0;
            if (!reference) {
                if (written >= kOutputLimit) break;
                store<uint8_t>(out + written, load<uint8_t>(literals + literal++));
                store<uint8_t>(out + written + 1, load<uint8_t>(literals + literal++));
                written += 2;
                continue;
            }
            const uint32_t bit = highBit & 7;
            const uint32_t high =
                ((load<uint8_t>(frame[kHighBits] + (highBit >> 3)) & load<uint8_t>(frame[kMasks] + bit)) >> bit) << 5;
            ++highBit;
            const uint8_t code = load<uint8_t>(literals + literal++);
            store<uint8_t>(frame[kScratch], code);
            store<uint32_t>(frame[kStreamOffset], code & 7u);   // the length code
            const uint32_t distance = ((high | ((code & 248u) >> 3)) + 1) << 2;
            uint32_t from = out + (written - distance);
            store<uint32_t>(frame[kScratch], written - distance);
            store<uint32_t>(frame[kScratch], load<uint32_t>(frame[kStreamOffset]) + 1);
            for (uint32_t copied = 0;;) {
                store<uint8_t>(out + written, load<uint8_t>(from++));
                ++copied;
                ++written;
                if (copied > load<uint32_t>(frame[kScratch])) break;
                loop_back_edge(kCopyLoop);
            }
            if ((load<uint32_t>(frame[kStreamOffset]) & 1) != 0) {
                store<uint8_t>(out + written, load<uint8_t>(literals + literal++));
                ++written;
            }
            const uint16_t left = static_cast<uint16_t>(load<uint16_t>(frame[kReferencesLeft]) - 1);
            store<uint16_t>(frame[kReferencesLeft], left);
            if (left == 0) store<uint32_t>(frame[kReferencesOn], 0);
        }
        store<uint32_t>(frame[kRound], load<uint32_t>(frame[kRound]) + 1);
        if (written >= kOutputLimit) break;
        loop_back_edge(kRoundLoop);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C118E16, replay_file_unpack, game::save::unpack_card_file)
