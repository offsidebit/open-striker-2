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
    constexpr uint32_t kHead = 120, kData = 128;
    constexpr uint32_t kOutputLimit = 18308;
    constexpr uint32_t kFlagLoop = 0x0C118E78, kHighLoop = 0x0C118E9C, kStepLoop = 0x0C118ED8;
    constexpr uint32_t kCopyLoop = 0x0C118F52, kRoundLoop = 0x0C118EB6;

    // The file: the steps' bytes, then one flag bit per step, then one high bit per reference.
    const uint32_t literals = file + kData;
    const uint32_t flags = literals + load<uint16_t>(file + kHead + 0);
    const uint32_t flagBytes = (load<uint16_t>(file + kHead + 2) >> 3) + 1u;
    const uint32_t highBits = flags + flagBytes;
    uint16_t referencesLeft = load<uint16_t>(file + kHead + 4);
    for (uint32_t i = 1; i < flagBytes; ++i) loop_back_edge(kFlagLoop);
    for (uint32_t i = 1; i < (referencesLeft >> 3) + 1u; ++i) loop_back_edge(kHighLoop);

    bool referencesOn = true;
    uint32_t written = 0, literal = 0, highBit = 0;
    for (uint32_t round = 0;; ++round) {
        for (uint32_t step = 0; step < 8; ++step) {
            loop_back_edge(kStepLoop);
            const bool reference = referencesOn && (load<uint8_t>(flags + round) >> step & 1) != 0;
            if (!reference) {
                if (written >= kOutputLimit) break;
                store<uint8_t>(out + written, load<uint8_t>(literals + literal++));
                store<uint8_t>(out + written + 1, load<uint8_t>(literals + literal++));
                written += 2;
                continue;
            }
            const uint32_t high = (load<uint8_t>(highBits + (highBit >> 3)) >> (highBit & 7) & 1u) << 5;
            ++highBit;
            const uint8_t code = load<uint8_t>(literals + literal++);
            const uint32_t lengthCode = code & 7u;
            const uint32_t distance = ((high | (code >> 3)) + 1) << 2;
            uint32_t from = out + (written - distance);
            for (uint32_t copied = 0;;) {
                store<uint8_t>(out + written, load<uint8_t>(from++));
                ++copied;
                ++written;
                if (copied > lengthCode + 1) break;
                loop_back_edge(kCopyLoop);
            }
            if ((lengthCode & 1) != 0) {
                store<uint8_t>(out + written, load<uint8_t>(literals + literal++));
                ++written;
            }
            if (--referencesLeft == 0) referencesOn = false;
        }
        if (written >= kOutputLimit) break;
        loop_back_edge(kRoundLoop);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C118E16, replay_file_unpack, game::save::unpack_card_file)
