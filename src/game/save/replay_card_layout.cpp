// The goal replay's memory-card layout: replay_pack_for_save turns the replay record (27 blocks of 768 bytes: a
// header block, then 24 frames' worth of player and ball data) into the packed file image written to the card, and
// replay_unpack_from_save does the reverse on a file read back. Both are the same walk over the two layouts: a few
// header bitfields and bytes, 22 words / bytes per table, then the per-frame fields packed by small helpers (one pair
// for each direction), then 24 runs of 24 raw bytes copied as they are.
//
// The helpers each direction calls, in the order of the walk:
//   pack:   match_unpack_bitfield_2313 / _3856 (player pieces), match_store_quad_args (records), _4095 (positions)
//   unpack: match_unpack_bitfield_pair_4874 / _4874, match_store_triple, match_unpack_bitfield_4877
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::save {
namespace {

// The helpers of each direction (see above). `piece` takes (card, cardByte, replay piece); `pieceAfter` also the
// address of the previous piece in r7; `record` takes (card, cardByte, replay record); `position` (card, a, b).
// Then the heads of the original's loops that call them (their back-edges are interrupt safe points).
struct LayoutCalls {
    uint32_t piece, pieceAfter, record, position;
    uint32_t headerPieces, framePieces, blockPieces, headerRecords, frameRecords, blockRecords, positions;
};
constexpr LayoutCalls kPackCalls = {0x0C117D3E, 0x0C117BCE, 0x0C117DE4, 0x0C117E54, 0x0C117A80, 0x0C117AAA,
                                    0x0C117AD2, 0x0C117B0A, 0x0C117B22, 0x0C117B3A, 0x0C117B66};
constexpr LayoutCalls kUnpackCalls = {0x0C1184E4, 0x0C1183C4, 0x0C118580, 0x0C1185E4, 0x0C118284, 0x0C1182AE,
                                      0x0C1182D6, 0x0C11830C, 0x0C118322, 0x0C11833A, 0x0C118360};

// The original's frame: r8..r13 and pr pushed, 28 bytes of locals.
constexpr uint32_t kFrameBytes = 56;

// Replay record.
constexpr uint32_t kReplayBlockBytes = 768;
constexpr uint32_t kReplayFrames = 24;
constexpr uint32_t kReplayTableA = 96;    // 22 words; its byte table at +88 (replay + 184), a fourth word at +112
constexpr uint32_t kReplayTableB = 560;   // 22 words; the bitfield word at +88 (replay + 648)
constexpr uint32_t kReplayBytesC = 744;   // 22 bytes, then two more at +22 / +23; per frame block: 24 raw bytes
constexpr uint32_t kReplayPieceStep = 12, kReplayPreviousPiece = 84;
constexpr uint32_t kReplayRecordStep = 116;
constexpr uint32_t kReplayPositionA = 652;   // = kReplayTableB + 92

// Card image.
constexpr uint32_t kCardTableA = 8, kCardBytesA = 96, kCardTableB = 120, kCardBytesC = 212;
constexpr uint32_t kCardBitfieldB = 208;
constexpr uint32_t kCardPieces = 236, kCardPieceBytes = 1832;     // 4 bytes / 1 byte per piece
constexpr uint32_t kCardRecords = 2232, kCardRecordBytes = 13320;  // 112 bytes / 1 byte per record
constexpr uint32_t kCardRecordStep = 112;
constexpr uint32_t kCardPositions = 13420, kCardPositionStep = 88;
constexpr uint32_t kCardRawBytes = 17732;
constexpr uint32_t kRawRun = 24;

constexpr uint32_t kTableEntries = 22;
constexpr uint32_t kPiecesPerBlock = 7, kRecordsPerBlock = 3;
// The four 3/2/5/5-bit fields of the bitfield word at replay + 648 / card + 208 (offset << 8 | width).
constexpr uint32_t kSmallFields[] = {3, 770, 1285, 2565};

// The per-frame part shared by both directions: pieces, records and positions through the helpers of `calls`, from
// the replay at `replay` to the card image at `card` (or back), with the same counters and addresses the original
// keeps in r8..r13 and its locals.
void walk_frames(const LayoutCalls& calls, uint32_t replay, uint32_t card) {
    // Pieces: one of the header block and 7 pairs after it, then per frame block one more (r7 = the previous block's
    // +84) and 7 pairs. Each piece is 12 bytes after the one before.
    uint32_t cardPiece = card + kCardPieces, cardPieceByte = card + kCardPieceBytes;
    const auto piece_pairs = [&](uint32_t piece, uint32_t loopHead) {
        for (uint32_t n = kPiecesPerBlock; n != 0; --n) {
            const uint32_t previous = piece;
            ++cardPieceByte;
            piece += kReplayPieceStep;
            cardPiece += 4;
            call_game(calls.pieceAfter, cardPiece, cardPieceByte, piece, previous);
            ++cardPieceByte;
            cardPiece += 4;
            call_game(calls.piece, cardPiece, cardPieceByte, piece);
            if (n != 1) loop_back_edge(loopHead);
        }
    };
    call_game(calls.piece, cardPiece, cardPieceByte, replay);
    piece_pairs(replay, calls.headerPieces);
    uint32_t block = replay;
    for (uint32_t n = kReplayFrames; n != 0; --n) {
        const uint32_t previous = block + kReplayPreviousPiece;
        ++cardPieceByte;
        cardPiece += 4;
        block += kReplayBlockBytes;
        call_game(calls.pieceAfter, cardPiece, cardPieceByte, block, previous);
        ++cardPieceByte;
        cardPiece += 4;
        call_game(calls.piece, cardPiece, cardPieceByte, block);
        piece_pairs(block, calls.blockPieces);
        if (n != 1) loop_back_edge(calls.framePieces);
    }

    // Records: three of the header block, then per block one at +96 and three more 116 bytes apart.
    uint32_t cardRecord = card + kCardRecords, cardRecordByte = card + kCardRecordBytes;
    uint32_t record = replay + kReplayTableA;
    for (uint32_t n = kRecordsPerBlock; n != 0; --n) {
        record += kReplayRecordStep;
        call_game(calls.record, cardRecord, cardRecordByte, record);
        cardRecord += kCardRecordStep;
        ++cardRecordByte;
        if (n != 1) loop_back_edge(calls.headerRecords);
    }
    block = replay;
    for (uint32_t n = kReplayFrames; n != 0; --n) {
        block += kReplayBlockBytes;
        record = block + kReplayTableA;
        call_game(calls.record, cardRecord, cardRecordByte, record);
        ++cardRecordByte;
        cardRecord += kCardRecordStep;
        for (uint32_t m = kRecordsPerBlock; m != 0; --m) {
            record += kReplayRecordStep;
            call_game(calls.record, cardRecord, cardRecordByte, record);
            cardRecord += kCardRecordStep;
            ++cardRecordByte;
            if (m != 1) loop_back_edge(calls.blockRecords);
        }
        if (n != 1) loop_back_edge(calls.frameRecords);
    }

    // Positions: one pair of the header block, then two per block.
    uint32_t cardPosition = card + kCardPositions;
    call_game(calls.position, cardPosition, replay + kReplayPositionA, replay + kReplayTableB);
    cardPosition += kCardPositionStep;
    block = replay;
    for (uint32_t n = kReplayFrames; n != 0; --n) {
        const uint32_t previousA = block + kReplayPositionA;
        block += kReplayBlockBytes;
        const uint32_t tableB = block + kReplayTableB;
        call_game(calls.position, cardPosition, tableB, previousA);
        cardPosition += kCardPositionStep;
        call_game(calls.position, cardPosition, tableB + 92, tableB);
        cardPosition += kCardPositionStep;
        if (n != 1) loop_back_edge(calls.positions);
    }
}

}  // namespace

// replay_pack_for_save @0C117894: packs the replay record at `replay` into the card image at `card`.
void replay_pack_for_save(uint32_t replay, uint32_t card) {
    GuestFrame frame(kFrameBytes);
    const uint32_t tableA = replay + kReplayTableA, tableB = replay + kReplayTableB, bytesC = replay + kReplayBytesC;

    bitfield_store_s32(card, 4112, static_cast<uint32_t>(bitfield_extract_s32(replay + 4, 3856)));
    bitfield_store_u32(card + 4, 13, bitfield_extract_u32(replay, 2573));
    bitfield_store_s32(card, 271, static_cast<uint32_t>(bitfield_extract_s32(replay + 4, 15)));
    bitfield_store_u32(card + 4, 3333, bitfield_extract_u32(replay, 5));
    bitfield_store_u32(card + 4, 4613, bitfield_extract_u32(replay + 8, 4613));
    bitfield_store_u32(card + 4, 5889, (load<int8_t>(replay + 8) & 8) != 0 ? 1 : 0);
    store<uint8_t>(card + 118, load<uint8_t>(tableA + 110));
    store<uint8_t>(card + 119, load<uint8_t>(tableA + 111));
    bitfield_store_s32(card + 4, 6152, signed_index(load<int8_t>(tableA + 112)));
    store<uint8_t>(card + 234, load<uint8_t>(bytesC + 22));
    store<uint8_t>(card + 235, load<uint8_t>(bytesC + 23));
    for (const uint32_t field : kSmallFields)
        bitfield_store_u32(card + kCardBitfieldB, field, bitfield_extract_u32(tableB + 88, field));

    for (uint32_t i = 0; i < kTableEntries; ++i) {
        store<uint32_t>(card + kCardTableA + 4 * i, load<uint32_t>(tableA + 4 * i));
        store<uint8_t>(card + kCardBytesA + i, load<uint8_t>(tableA + 88 + i));
        store<uint32_t>(card + kCardTableB + 4 * i, load<uint32_t>(tableB + 4 * i));
        store<uint8_t>(card + kCardBytesC + i, load<uint8_t>(bytesC + i));
    }

    walk_frames(kPackCalls, replay, card);

    uint32_t block = replay, raw = card + kCardRawBytes;
    for (uint32_t n = kReplayFrames; n != 0; --n) {
        block += kReplayBlockBytes;
        copy_bytes(raw, block + kReplayBytesC, kRawRun);
        raw += kRawRun;
    }
}

// replay_unpack_from_save @0C118098: unpacks the card image at `card` into the replay record at `replay`.
void replay_unpack_from_save(uint32_t replay, uint32_t card) {
    GuestFrame frame(kFrameBytes);
    const uint32_t tableA = replay + kReplayTableA, tableB = replay + kReplayTableB, bytesC = replay + kReplayBytesC;

    bitfield_store_s32(replay + 4, 3856, static_cast<uint32_t>(bitfield_extract_s32(card, 4112)));
    bitfield_store_u32(replay, 2573, bitfield_extract_u32(card + 4, 13));
    bitfield_store_s32(replay + 4, 15, static_cast<uint32_t>(bitfield_extract_s32(card, 271)));
    bitfield_store_u32(replay, 5, bitfield_extract_u32(card + 4, 3333));
    bitfield_store_u32(replay + 8, 4613, bitfield_extract_u32(card + 4, 4613));
    bitfield_store_u32(replay + 8, 7169, static_cast<uint32_t>(load<int8_t>(card + 5) & 1));
    store<uint8_t>(tableA + 110, load<uint8_t>(card + 118));
    store<uint8_t>(tableA + 111, load<uint8_t>(card + 119));
    store<uint8_t>(tableA + 112, static_cast<uint8_t>(bitfield_extract_s32(card + 4, 6152)));
    store<uint8_t>(bytesC + 22, load<uint8_t>(card + 234));
    store<uint8_t>(bytesC + 23, load<uint8_t>(card + 235));
    for (const uint32_t field : kSmallFields)
        bitfield_store_u32(tableB + 88, field, bitfield_extract_u32(card + kCardBitfieldB, field));

    // Last entry first.
    for (int32_t i = kTableEntries - 1; i >= 0; --i) {
        const uint32_t n = static_cast<uint32_t>(i);
        store<uint32_t>(tableA + 4 * n, load<uint32_t>(card + kCardTableA + 4 * n));
        store<uint8_t>(tableA + 88 + n, load<uint8_t>(card + kCardBytesA + n));
        store<uint32_t>(tableB + 4 * n, load<uint32_t>(card + kCardTableB + 4 * n));
        store<uint8_t>(bytesC + n, load<uint8_t>(card + kCardBytesC + n));
    }

    walk_frames(kUnpackCalls, replay, card);

    uint32_t block = replay, raw = card + kCardRawBytes;
    for (uint32_t n = kReplayFrames; n != 0; --n) {
        block += kReplayBlockBytes;
        copy_bytes(block + kReplayBytesC, raw, kRawRun);
        raw += kRawRun;
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C117894, replay_pack_for_save, game::save::replay_pack_for_save)
VS2_GAME_FUNCTION(0x0C118098, replay_unpack_from_save, game::save::replay_unpack_from_save)
