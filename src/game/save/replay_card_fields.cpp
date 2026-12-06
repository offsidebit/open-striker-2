// The small packers of the goal replay's memory-card layout (replay_card_layout.cpp walks the two layouts and calls
// these once per piece, record and position block): each direction has one helper for a player piece (the first of a
// run), one for a piece stored as a difference to the previous one, one for a 116-byte record and one for a block of
// 22 positions stored as differences to the previous frame's.
//
// A piece is 12 bytes of the replay (three words of bitfields) packed into one card word plus one card byte; positions
// are 22 words (two signed 13/14-bit coordinates and a 5-bit field each) followed by a word of four small fields whose
// 15 bits go to bit 0 of 15 card words. All fields are moved with the compiler's bitfield helpers (see
// libc/runtime.h); `packed` descriptors hold the field's offset from the top of the word in bits 8..15 and its width
// in bits 0..7.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "sh4ctx.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t field(uint32_t offset, uint32_t width) { return offset << 8 | width; }

// math_bitfield_extract_u8 (0C02F964): the field of the (sign-extended) byte at `address`, taken from the top of its
// low byte as the word forms do.
uint32_t bitfield_extract_u8(uint32_t address, uint32_t packed) {
    const uint32_t byte = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
    return op_shld(op_shld(byte, ((packed >> 8) & 0xFF) + 24), (packed & 0xFF) - 32);
}

// bfsbu (0C02F884, Katana SDK): stores the low `width` bits of `value` into the field of the byte at `address`,
// keeping the other bits; returns what it leaves in r0, the stored field zero-extended.
uint32_t bitfield_store_u8(uint32_t address, uint32_t packed, uint32_t value) {
    const uint32_t width = packed & 0xFF, offset = ((packed >> 8) & 0xFF) + 24;
    const uint32_t old = static_cast<uint32_t>(static_cast<int32_t>(load<int8_t>(address)));
    const uint32_t up = 32 - width;
    const uint32_t raised = op_shld(value, up);
    const uint32_t stored = op_shld(op_shld(old, offset) ^ raised, 0 - up);
    store<uint8_t>(address, static_cast<uint8_t>(op_shld(stored, up - offset) ^ old));
    return op_shld(raised, 0 - up);
}

// 1 when `mask` is set in the byte at `address` (`tst` / `movt` / `add #-1` / `neg`).
uint32_t byte_flag(uint32_t address, uint32_t mask) { return (load<uint8_t>(address) & mask) != 0 ? 1 : 0; }

// `value` limited to -limit..limit.
int32_t clamp(int32_t value, int32_t limit) {
    if (value < -limit) return -limit;
    if (value > limit) return limit;
    return value;
}

// Pieces: replay piece words +0, +4, +8; card word and card byte.
constexpr uint32_t kPieceWordA = 0, kPieceWordB = 4, kPieceWordC = 8;
// Records: 22 words, the 22 bytes after them and two more bytes copied; the replay's byte +112 goes to the card byte.
constexpr uint32_t kRecordWordBytes = 88, kRecordByte110 = 110, kRecordByte111 = 111, kRecordByte112 = 112;
// Positions: 22 words, then the word of small fields (4 fields of 5, 5, 3 and 2 bits).
constexpr uint32_t kPositionWordBytes = 88, kSmallFieldsWord = 88;
constexpr int32_t kPositionLimit = 4095;
constexpr uint32_t kCardFlag = field(31, 1);   // bit 0 of a card word
struct SmallField {
    uint32_t packed, width;
};
constexpr SmallField kSmallFields[] = {{field(5, 5), 5}, {field(10, 5), 5}, {field(0, 3), 3}, {field(3, 2), 2}};

}  // namespace

// match_unpack_bitfield_2313 @0C117D3E (pack): a piece's three words into the card word `card` and the low and high
// nibble of the card byte.
uint32_t pack_piece(uint32_t card, uint32_t cardByte, uint32_t piece) {
    bitfield_store_s32(card, field(19, 10), bitfield_extract_s32(piece + kPieceWordC, field(9, 9)));
    bitfield_store_s32(card, field(0, 9), bitfield_extract_s32(piece + kPieceWordA, field(23, 9)));
    bitfield_store_s32(card, field(9, 10), bitfield_extract_s32(piece + kPieceWordC, field(0, 9)));
    bitfield_store_u32(card, field(31, 1), byte_flag(piece + kPieceWordC, 4));
    bitfield_store_u32(card, field(29, 1), (bitfield_extract_u32(piece + kPieceWordA, field(5, 5)) & 16) >> 4);
    bitfield_store_u32(card, field(30, 1), (bitfield_extract_u32(piece + kPieceWordC, field(23, 5)) & 16) >> 4);
    bitfield_store_u8(cardByte, field(0, 4), bitfield_extract_u32(piece + kPieceWordA, field(5, 5)) & 15);
    return bitfield_store_u8(cardByte, field(4, 4), bitfield_extract_u32(piece + kPieceWordC, field(23, 5)) & 15);
}

// match_unpack_bitfield_3856 @0C117BCE (pack): a piece stored as its difference to `previous` (the piece before it):
// two 9-bit and one 8-bit signed difference, limited to +-511 / +-255, then the same flags and nibbles as pack_piece
// (the flag from bit 3 of the piece's byte +8 instead of bit 2).
uint32_t pack_piece_after(uint32_t card, uint32_t cardByte, uint32_t piece, uint32_t previous) {
    int32_t first = bitfield_extract_s32(piece + kPieceWordB, field(15, 16));
    first -= bitfield_extract_s32(previous + kPieceWordB, field(15, 16));
    first -= bitfield_extract_s32(previous + kPieceWordC, field(9, 9));
    int32_t second = bitfield_extract_s32(piece + kPieceWordB, field(0, 15));
    second -= bitfield_extract_s32(previous + kPieceWordB, field(0, 15));
    second -= bitfield_extract_s32(previous + kPieceWordC, field(0, 9));
    const uint32_t current = bitfield_extract_u32(piece + kPieceWordA, field(10, 13));
    const uint32_t before = bitfield_extract_u32(previous + kPieceWordA, field(10, 13));
    const int32_t third =
        static_cast<int32_t>(current - before) - bitfield_extract_s32(previous + kPieceWordA, field(23, 9));

    bitfield_store_s32(card, field(19, 10), static_cast<uint32_t>(clamp(first, 511)));
    bitfield_store_s32(card, field(9, 10), static_cast<uint32_t>(clamp(second, 511)));
    bitfield_store_s32(card, field(0, 9), static_cast<uint32_t>(clamp(third, 255)));
    bitfield_store_u32(card, field(31, 1), byte_flag(piece + kPieceWordC, 8));
    bitfield_store_u32(card, field(29, 1), (bitfield_extract_u32(piece + kPieceWordA, field(0, 5)) & 16) >> 4);
    bitfield_store_u32(card, field(30, 1), (bitfield_extract_u32(piece + kPieceWordC, field(18, 5)) & 16) >> 4);
    bitfield_store_u8(cardByte, field(0, 4), bitfield_extract_u32(piece + kPieceWordA, field(0, 5)) & 15);
    return bitfield_store_u8(cardByte, field(4, 4), bitfield_extract_u32(piece + kPieceWordC, field(18, 5)) & 15);
}

// match_store_quad_args @0C117DE4 (pack): a 116-byte replay record onto the 112-byte card record: 22 words and 22
// bytes interleaved, bytes +110 and +111, and the record's byte +112 into the card byte.
void pack_record(uint32_t card, uint32_t cardByte, uint32_t record) {
    for (uint32_t offset = 0, index = 0;; ++index) {
        store<uint32_t>(card + offset, load<uint32_t>(record + offset));
        offset += 4;
        store<uint8_t>(card + kRecordWordBytes + index, load<uint8_t>(record + kRecordWordBytes + index));
        if (offset >= kRecordWordBytes) break;
        loop_back_edge(0x0C117DF6);
    }
    store<uint8_t>(card + kRecordByte110, load<uint8_t>(record + kRecordByte110));
    store<uint8_t>(card + kRecordByte111, load<uint8_t>(record + kRecordByte111));
    store<uint8_t>(cardByte, load<uint8_t>(record + kRecordByte112));
}

// match_unpack_bitfield_4095 @0C117E54 (pack): 22 positions of `current` as differences to `previous` (the two
// coordinates limited to +-4095, the 5-bit field as it is), then the bits of the four small fields of `current`'s word
// +88, highest first, each into bit 0 of one of 15 card words.
uint32_t pack_positions(uint32_t card, uint32_t current, uint32_t previous) {
    for (uint32_t offset = 0;;) {
        const int32_t x = bitfield_extract_s32(current + offset, field(0, 14)) -
                          bitfield_extract_s32(previous + offset, field(0, 14));
        bitfield_store_s32(card + offset, field(0, 13), static_cast<uint32_t>(clamp(x, kPositionLimit)));
        const int32_t z = bitfield_extract_s32(current + offset, field(19, 13)) -
                          bitfield_extract_s32(previous + offset, field(19, 13));
        bitfield_store_s32(card + offset, field(13, 13), static_cast<uint32_t>(clamp(z, kPositionLimit)));
        bitfield_store_s32(card + offset, field(26, 5), bitfield_extract_s32(current + offset, field(14, 5)));
        offset += 4;
        if (offset >= kPositionWordBytes) break;
        loop_back_edge(0x0C117E64);
    }
    uint32_t result = 0, cardWord = card;
    for (const SmallField& small : kSmallFields) {
        for (uint32_t bit = small.width; bit-- != 0; cardWord += 4) {
            const uint32_t value = bitfield_extract_u32(current + kSmallFieldsWord, small.packed);
            result = bitfield_store_s32(cardWord, kCardFlag, (value & (1u << bit)) >> bit);
        }
    }
    return result;
}

// match_store_triple @0C118580 (unpack): the reverse of pack_record.
void unpack_record(uint32_t card, uint32_t cardByte, uint32_t record) {
    for (uint32_t offset = 0, index = 0;; ++index) {
        store<uint32_t>(record + offset, load<uint32_t>(card + offset));
        offset += 4;
        store<uint8_t>(record + kRecordWordBytes + index, load<uint8_t>(card + kRecordWordBytes + index));
        if (offset >= kRecordWordBytes) break;
        loop_back_edge(0x0C118592);
    }
    store<uint8_t>(record + kRecordByte110, load<uint8_t>(card + kRecordByte110));
    store<uint8_t>(record + kRecordByte111, load<uint8_t>(card + kRecordByte111));
    store<uint8_t>(record + kRecordByte112, load<uint8_t>(cardByte));
}

// match_unpack_bitfield_4874 @0C1183C4 (unpack): the reverse of pack_piece_after: each difference of the card word
// `card` is added to the sum of the previous piece's fields and the previous card word's (`card` - 4).
uint32_t unpack_piece_after(uint32_t card, uint32_t cardByte, uint32_t piece, uint32_t previous) {
    const uint32_t cardBefore = card - 4;
    int32_t sum = bitfield_extract_s32(previous + kPieceWordB, field(15, 16));
    sum = bitfield_extract_s32(cardBefore, field(19, 10)) + sum;
    sum = bitfield_extract_s32(card, field(19, 10)) + sum;
    bitfield_store_s32(piece + kPieceWordB, field(15, 16), static_cast<uint32_t>(sum));
    sum = bitfield_extract_s32(previous + kPieceWordB, field(0, 15));
    sum = bitfield_extract_s32(cardBefore, field(9, 10)) + sum;
    sum = bitfield_extract_s32(card, field(9, 10)) + sum;
    bitfield_store_s32(piece + kPieceWordB, field(0, 15), static_cast<uint32_t>(sum));
    const int32_t before = bitfield_extract_s32(cardBefore, field(0, 9));
    const int32_t now = bitfield_extract_s32(card, field(0, 9));
    const uint32_t base = bitfield_extract_u32(previous + kPieceWordA, field(10, 13));
    bitfield_store_u32(piece + kPieceWordA, field(10, 13),
                       base + static_cast<uint32_t>(before) + static_cast<uint32_t>(now));
    bitfield_store_u32(piece + kPieceWordC, field(28, 1), load<uint8_t>(card) & 1);
    bitfield_store_u32(piece + kPieceWordA, field(0, 5),
                       (bitfield_extract_u8(cardByte, field(0, 4)) & 15) | byte_flag(card, 4) << 4);
    return bitfield_store_u32(piece + kPieceWordC, field(18, 5),
                              (load<uint8_t>(cardByte) & 15) | byte_flag(card, 2) << 4);
}

// match_unpack_bitfield_pair_4874 @0C1184E4 (unpack): the reverse of pack_piece.
uint32_t unpack_piece(uint32_t card, uint32_t cardByte, uint32_t piece) {
    bitfield_store_s32(piece + kPieceWordC, field(9, 9), bitfield_extract_s32(card, field(19, 10)));
    bitfield_store_s32(piece + kPieceWordA, field(23, 9), bitfield_extract_s32(card, field(0, 9)));
    bitfield_store_s32(piece + kPieceWordC, field(0, 9), bitfield_extract_s32(card, field(9, 10)));
    bitfield_store_u32(piece + kPieceWordC, field(29, 1), load<uint8_t>(card) & 1);
    bitfield_store_u32(piece + kPieceWordA, field(5, 5),
                       (bitfield_extract_u8(cardByte, field(0, 4)) & 15) | byte_flag(card, 4) << 4);
    return bitfield_store_u32(piece + kPieceWordC, field(23, 5),
                              (load<uint8_t>(cardByte) & 15) | byte_flag(card, 2) << 4);
}

// match_unpack_bitfield_4877 @0C1185E4 (unpack): the reverse of pack_positions: 22 positions of `previous` plus the
// card's differences into `replay`, then the four small fields of `replay`'s word +88 from bit 0 of 15 card words.
uint32_t unpack_positions(uint32_t card, uint32_t replay, uint32_t previous) {
    for (uint32_t offset = 0;;) {
        const int32_t base = bitfield_extract_s32(previous + offset, field(0, 14));
        bitfield_store_s32(replay + offset, field(0, 14),
                           static_cast<uint32_t>(bitfield_extract_s32(card + offset, field(0, 13)) + base));
        const int32_t baseZ = bitfield_extract_s32(previous + offset, field(19, 13));
        bitfield_store_s32(replay + offset, field(19, 13),
                           static_cast<uint32_t>(bitfield_extract_s32(card + offset, field(13, 13)) + baseZ));
        bitfield_store_s32(replay + offset, field(14, 5), bitfield_extract_s32(card + offset, field(26, 5)));
        offset += 4;
        if (offset >= kPositionWordBytes) break;
        loop_back_edge(0x0C1185F0);
    }
    uint32_t result = 0, cardWord = card;
    for (const SmallField& small : kSmallFields) {
        uint32_t value = 0;
        for (uint32_t bit = small.width; bit-- != 0; cardWord += 4) value |= (load<uint8_t>(cardWord) & 1) << bit;
        result = bitfield_store_u32(replay + kSmallFieldsWord, small.packed, value);
    }
    return result;
}

namespace {
constexpr uint32_t kReplayPackForSave = 0x0C117894;    // replay_pack_for_save(replay, card image)
constexpr uint32_t kReplayUnpackFromSave = 0x0C118098; // replay_unpack_from_save(replay, card image)
constexpr uint32_t kPackFields = 0x0C1187D8;           // match_pack_fields_4164(card image, file) -> file size
constexpr uint32_t kUnpackFields = 0x0C118E16;         // replay_file_unpack(card image, file)
constexpr uint32_t kReplay = 0x0C25B790;               // the goal replay record
constexpr uint32_t kReplayFile = 0x0C345FB0;           // the file image written to / read from the card
constexpr uint32_t kGoalRecord = 0x0C29E1A0;           // goal record 0, its first 120 bytes head the file
constexpr uint32_t kGoalRecordHeadBytes = 120;
constexpr uint32_t kCardImageBytes = 18308;            // the card image, a local of both routines
}  // namespace

// match_replay_pack_for_save @0C118FD4: packs the goal replay into a card image on the stack, packs that into the
// file image and copies the head of goal record 0 over the file's first 120 bytes; returns what the second packer
// returned (the file's size).
uint32_t pack_replay_file() {
    GuestFrame frame(8 + kCardImageBytes);   // r13, pr and the card image
    const uint32_t image = frame[0];
    call_game(kReplayPackForSave, kReplay, image);
    const uint32_t size = call_game<uint32_t>(kPackFields, image, kReplayFile);
    for (uint32_t offset = 0;;) {
        store<uint32_t>(kReplayFile + offset, load<uint32_t>(kGoalRecord + offset));
        offset += 4;
        if (offset >= kGoalRecordHeadBytes) break;
        loop_back_edge(0x0C118FF4);
    }
    return size;
}

// match_replay_unpack_for_load @0C119024: the reverse: the file image into a card image on the stack, that into the
// goal replay; returns what replay_unpack_from_save returned.
uint32_t unpack_replay_file() {
    GuestFrame frame(4 + kCardImageBytes);   // pr and the card image
    const uint32_t image = frame[0];
    call_game(kUnpackFields, image, kReplayFile);
    return call_game<uint32_t>(kReplayUnpackFromSave, kReplay, image);
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C117D3E, match_unpack_bitfield_2313, game::save::pack_piece)
VS2_GAME_FUNCTION(0x0C117BCE, match_unpack_bitfield_3856, game::save::pack_piece_after)
VS2_GAME_FUNCTION(0x0C117DE4, match_store_quad_args, game::save::pack_record)
VS2_GAME_FUNCTION(0x0C117E54, match_unpack_bitfield_4095, game::save::pack_positions)
VS2_GAME_FUNCTION(0x0C118580, match_store_triple, game::save::unpack_record)
VS2_GAME_FUNCTION(0x0C1183C4, match_unpack_bitfield_4874, game::save::unpack_piece_after)
VS2_GAME_FUNCTION(0x0C1184E4, match_unpack_bitfield_pair_4874, game::save::unpack_piece)
VS2_GAME_FUNCTION(0x0C1185E4, match_unpack_bitfield_4877, game::save::unpack_positions)
VS2_GAME_FUNCTION(0x0C118FD4, match_replay_pack_for_save, game::save::pack_replay_file)
VS2_GAME_FUNCTION(0x0C119024, match_replay_unpack_for_load, game::save::unpack_replay_file)
