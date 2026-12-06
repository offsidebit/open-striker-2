// The packer of the goal-replay file written to the memory card (0C1187D8, match_pack_fields_4164), the inverse of
// unpack_card_file (replay_file_unpack.cpp): the 18308-byte card image becomes a byte-pair LZ stream.
//
// The image is read in steps of two bytes. Each step looks for the current byte in a 256-byte window of the bytes
// already taken, at the window positions 4 * n back (n < 64); for each such candidate it counts how many of the next
// bytes also match (at most 8). The longest candidate (the first one on ties) becomes a reference: a set flag bit, a
// code byte (low five bits of the distance n in bits 3..7, length - 1 in bits 0..2) and one bit of the distance's
// sixth bit; otherwise two literal bytes follow a clear flag. A reference is followed by one literal byte when the
// image position after it is odd, so steps stay two bytes aligned.
//
// The file: +120 halfword (literal/code bytes, the flag stream's offset from +128), +122 halfword (flag bits),
// +124 halfword (distance bits), +126 and +127 the low byte of goal_type; from +128 the first four image bytes,
// the literal/code bytes, the flag bytes and the distance bytes. The caller copies the head of goal record 0 over
// the first 120 bytes.
//
// The original keeps everything in a 4420-byte stack frame. Nothing outside the function reads it (the function is a
// leaf and the frame is dead after the return), but its arrays sit next to each other and the original relies on that
// without knowing it: a flag stream longer than 1000 bytes runs into the distances array, and the distance-bit stream
// into the flag stream; both are written (OR) and read back (output) through the frame. The native frame keeps the
// same byte layout so those overruns behave the same.
#include <cstdint>
#include <cstring>

#include "abi.h"
#include "guest.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kGoalType = 0x0C2E48BC;   // u32 goal_type, its low byte ends the file head

// The original frame (offsets from r15 after the prologue); +0..+95 hold its scalar locals (native locals here).
constexpr uint32_t kFrameBytes = 4420;
constexpr uint32_t kDistanceBits = 96;     // 1000 bytes: the sixth bit of each reference's distance
constexpr uint32_t kFlagBits = 1096;       // 1000 bytes: one bit per step, set for a reference
constexpr uint32_t kDistances = 2096;      // 256 words: per candidate, the distance of its last extension
constexpr uint32_t kLengths = 3124;        // 256 words: per candidate, how many further bytes matched (< 8 + 1)
constexpr uint32_t kWindow = 4164;         // 256 bytes: the image bytes taken so far
constexpr uint32_t kStreamBytes = 1000, kTableWords = 256, kWindowBytes = 256;

constexpr uint32_t kImageBytes = 18308;
constexpr uint32_t kFileHead = 120, kFileData = 128;
constexpr uint32_t kHeadBytes = 4;          // image bytes copied as they are
constexpr uint32_t kFirstFlagBit = 2;       // the flag stream starts at bit 2
constexpr uint32_t kCandidates = 64;        // window positions looked at per step after the first 256 bytes
constexpr uint32_t kMaxLength = 8;
constexpr uint32_t kLinearEnd = 256;        // below this image position the window is not yet wrapped

struct PackFrame {
    uint8_t bytes[kFrameBytes] = {};

    uint32_t word(uint32_t offset) const {
        uint32_t value;
        std::memcpy(&value, bytes + offset, 4);
        return value;
    }
    void set_word(uint32_t offset, uint32_t value) { std::memcpy(bytes + offset, &value, 4); }
    uint32_t length(uint32_t candidate) const { return word(kLengths + 4 * candidate); }
    void set_length(uint32_t candidate, uint32_t value) { set_word(kLengths + 4 * candidate, value); }
    uint32_t distance(uint32_t candidate) const { return word(kDistances + 4 * candidate); }
    void set_distance(uint32_t candidate, uint32_t value) { set_word(kDistances + 4 * candidate, value); }
    uint8_t& window(uint32_t index) { return bytes[kWindow + index]; }
    // Sets bit `bit` of the stream at `stream` (byte bit >> 3, bit bit & 7) to `value` (OR).
    void or_bit(uint32_t stream, uint32_t bit, uint32_t value) {
        bytes[stream + (bit >> 3)] = static_cast<uint8_t>(bytes[stream + (bit >> 3)] | (value << (bit & 7)));
    }
};

// Picks the longest candidate among the first `candidates` (the first on ties) and clears their lengths; returns
// its length, with its distance in `distance`. Lengths and distances of candidates past the first are compared only
// when the first loses (`best >= length` keeps the earlier one).
uint32_t pick_longest(PackFrame& frame, uint32_t candidates, uint32_t& distance, uint32_t loopHead) {
    uint32_t best = frame.length(0);
    distance = frame.distance(0);
    frame.set_length(0, 0);
    uint32_t candidate = 1;
    if (candidate < candidates) {
        for (;;) {
            if (!(best >= frame.length(candidate))) {
                distance = frame.distance(candidate);
                best = frame.length(candidate);
            }
            frame.set_length(candidate, 0);
            ++candidate;
            if (candidate >= candidates) break;
            loop_back_edge(loopHead);
        }
    }
    return best;
}

// The reference's flag and distance bits and its code byte (bits 3..7: distance & 31, bits 0..2: length - 1).
uint8_t reference_code(PackFrame& frame, uint32_t& flagBit, uint16_t& distanceBit, uint32_t length,
                       uint32_t distance) {
    frame.or_bit(kFlagBits, flagBit, 1);
    ++flagBit;
    frame.or_bit(kDistanceBits, distanceBit, (distance & 0x20) >> 5);
    ++distanceBit;
    return static_cast<uint8_t>(((distance & 0x1F) << 3) | ((length + 255) & 7));
}

}  // namespace

// match_pack_fields_4164 @0C1187D8: packs the card image `image` into the file image `file`; returns the file's
// size (128 + the bytes written from +128).
uint32_t pack_card_file(uint32_t image, uint32_t file) {
    PackFrame frame;   // the original zeroes the window, both tables and both bit streams
    for (uint32_t i = 0; i < kWindowBytes; ++i) loop_back_edge(0x0C11880E);
    for (uint32_t i = 0; i < kStreamBytes; ++i) loop_back_edge(0x0C118838);
    static_assert(kTableWords == kWindowBytes, "the first loop clears the window and both tables");

    const uint32_t out = file + kFileData;
    uint32_t taken = 0, written = 0, windowEnd = 0;
    for (uint32_t i = 0; i < kHeadBytes; ++i) {
        loop_back_edge(0x0C118852);
        const uint8_t byte = load<uint8_t>(image + taken++);
        frame.window(i) = byte;
        store<uint8_t>(out + written++, byte);
        ++windowEnd;
    }
    uint32_t flagBit = kFirstFlagBit;
    uint16_t distanceBit = 0;
    uint8_t current = 0;

    // While the window is not yet full: candidates at windowEnd & 3, + 4, ... below windowEnd, compared up to image
    // position 256.
    for (;;) {
        current = load<uint8_t>(image + taken++);
        bool found = false;
        const uint32_t ahead = image + taken;
        const uint32_t positions = windowEnd >> 2;
        uint32_t remaining = positions, candidates = 0;
        uint32_t position = windowEnd & 3;
        for (uint32_t step = 0; step < positions; ++step, --remaining, position += 4) {
            loop_back_edge(0x0C1188C4);
            if (current != frame.window(position)) continue;
            const uint32_t limit = remaining * 4 - 1;
            uint32_t at = taken, from = position + 1, next = ahead;
            for (uint32_t length = 1; length < limit;) {
                if (static_cast<int8_t>(load<uint8_t>(next)) != static_cast<int8_t>(frame.window(from))) break;
                if (frame.length(candidates) >= kMaxLength) break;
                if (at >= kLinearEnd) break;
                frame.set_length(candidates, frame.length(candidates) + 1);
                frame.set_distance(candidates, remaining - 1);
                found = true;
                ++length;
                ++at;
                ++from;
                ++next;
                if (length >= limit) break;
                loop_back_edge(0x0C11890C);
            }
            ++candidates;
        }
        if (!found) {   // two literal bytes
            frame.window(windowEnd++) = current;
            ++flagBit;
            store<uint8_t>(out + written++, current);
            current = load<uint8_t>(image + taken++);
            frame.window(windowEnd++) = current;
            store<uint8_t>(out + written++, current);
        } else {
            uint32_t distance = 0;
            const uint32_t length = pick_longest(frame, candidates, distance, 0x0C118A02);
            frame.window(windowEnd++) = current;
            if (length > 0) {
                for (uint32_t copied = 0;;) {
                    current = load<uint8_t>(image + taken);
                    frame.window(windowEnd++) = current;
                    ++copied;
                    ++taken;
                    if (copied >= length) break;
                    loop_back_edge(0x0C118A52);
                }
            }
            store<uint8_t>(out + written++, reference_code(frame, flagBit, distanceBit, length, distance));
            if ((taken & 1) != 0) {
                current = load<uint8_t>(image + taken++);
                frame.window(windowEnd++) = current;
                store<uint8_t>(out + written++, current);
            }
        }
        if (taken >= kLinearEnd) break;
        loop_back_edge(0x0C118886);
    }

    // The rest: the window wraps (positions are taken & 255), 64 candidates per step.
    for (;;) {
        uint32_t windowAt = taken & 0xFF;
        current = load<uint8_t>(image + taken++);
        bool found = false;
        const uint32_t ahead = image + taken;
        uint32_t remaining = kCandidates, candidates = 0, position = windowAt;
        for (uint32_t step = 0;;) {
            const uint32_t at = position & 0xFF;
            if (frame.window(at) == current) {
                const uint32_t limit = remaining * 4 - 1;
                uint32_t from = at + 1, next = ahead;
                for (uint32_t length = 1; length < limit;) {
                    if (load<uint8_t>(next) != frame.window(from & 0xFF)) break;
                    if (frame.length(candidates) >= kMaxLength) break;
                    frame.set_length(candidates, frame.length(candidates) + 1);
                    frame.set_distance(candidates, remaining - 1);
                    found = true;
                    ++length;
                    ++from;
                    ++next;
                    if (length >= limit) break;
                    loop_back_edge(0x0C118B94);
                }
                ++candidates;
            }
            --remaining;
            ++step;
            position += 4;
            if (step >= kCandidates) break;
            loop_back_edge(0x0C118B42);
        }
        if (!found) {   // two literal bytes
            frame.window(windowAt++) = current;
            store<uint8_t>(out + written++, current);
            ++flagBit;
            current = load<uint8_t>(image + taken++);
            frame.window(windowAt & 0xFF) = current;
            store<uint8_t>(out + written++, current);
        } else {
            uint32_t distance = 0;
            const uint32_t length = pick_longest(frame, candidates, distance, 0x0C118C74);
            frame.window(windowAt++) = current;
            if (length > 0) {
                for (uint32_t copied = 0;;) {
                    current = load<uint8_t>(image + taken);
                    frame.window(windowAt & 0xFF) = current;
                    ++windowAt;
                    ++copied;
                    ++taken;
                    if (copied >= length) break;
                    loop_back_edge(0x0C118CC4);
                }
            }
            store<uint8_t>(out + written++, reference_code(frame, flagBit, distanceBit, length, distance));
            if ((taken & 1) != 0) {
                current = load<uint8_t>(image + taken++);
                frame.window(windowAt & 0xFF) = current;
                store<uint8_t>(out + written++, current);
            }
        }
        if (taken >= kImageBytes) break;
        loop_back_edge(0x0C118B1E);
    }

    // The flag bytes, then the distance bytes (each stream one byte longer than its bits need).
    const uint32_t codeBytes = written;
    const auto copy_stream = [&](uint32_t stream, uint32_t bits, uint32_t loopHead) {
        const uint32_t count = (bits >> 3) + 1;
        if (count > 0) {
            for (uint32_t i = 0;;) {
                const uint8_t byte = frame.bytes[stream + i];
                ++i;
                store<uint8_t>(out + written++, byte);
                if (i >= count) break;
                loop_back_edge(loopHead);
            }
        }
    };
    copy_stream(kFlagBits, flagBit, 0x0C118D9C);
    copy_stream(kDistanceBits, distanceBit, 0x0C118DCC);

    store<uint16_t>(out - 8, static_cast<uint16_t>(codeBytes));
    store<uint16_t>(out - 6, static_cast<uint16_t>(flagBit));
    store<uint16_t>(out - 4, distanceBit);
    store<uint8_t>(out - 2, static_cast<uint8_t>(load<uint32_t>(kGoalType)));
    store<uint8_t>(out - 1, static_cast<uint8_t>(load<uint32_t>(kGoalType)));
    static_assert(kFileData - 8 == kFileHead, "the head halfwords start at +120");
    return kFileData + written;
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C1187D8, replay_pack_card_file, game::save::pack_card_file)
