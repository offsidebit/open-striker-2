// The settings record (settings_record.h) and its packed copy in the save data block (0C2DBD9C).
//
// The first 48 bytes of the record are small settings (per-port assignments of 3 bits, 6-bit values, a few 2- and
// 7-bit ones); they are packed as bit fields into the words at +0..+24 of the save block with the Katana bit-field
// helpers (bfslu / bfswu; `packed` = offset from the top of the word << 8 | width). The rest of the record is copied
// byte for byte. Unpacking reverses it, reducing the per-port assignments modulo 5 and asking save_update_record to
// refresh both controller ports' masks.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "match/functions.h"
#include "save/functions.h"
#include "save/settings_record.h"

namespace vs2::game::save {
namespace {

constexpr uint32_t kSaveBlock = 0x0C2DBD9C;

// One bit field written by the pack: the settings byte at record offset `source` (masked, shifted right by `shift`)
// goes into the save word at `word`.
struct PackedField {
    uint32_t source;
    uint8_t mask;
    uint8_t shift;
    uint32_t word;
    uint32_t packed;
};

// In the original's order (some words receive fields from several groups).
constexpr PackedField kFieldsBeforeMode[] = {
    {19, 3, 0, 0, 0x1E02},   {22, 63, 0, 16, 0x0006}, {26, 63, 0, 16, 0x0606}, {30, 63, 0, 16, 0x1206},
    {34, 63, 0, 16, 0x0C06}, {42, 63, 0, 16, 0x1806}, {23, 63, 0, 20, 0x0C06}, {31, 63, 0, 20, 0x0606},
    {27, 63, 0, 24, 0x0306}, {35, 63, 0, 20, 0x0006}, {43, 63, 0, 20, 0x1206}, {21, 63, 3, 12, 0x1303},
    {29, 63, 0, 12, 0x1603}, {33, 63, 0, 12, 0x1C03}, {41, 63, 0, 12, 0x1903}, {24, 7, 0, 24, 0x0003},
    {44, 7, 0, 20, 0x1803},  {36, 7, 0, 20, 0x1B03},
};
constexpr uint32_t kModeWord = 24, kModePacked = 0x0E03;
constexpr uint8_t kModeMask = 7;
constexpr PackedField kFieldsAfterMode[] = {
    {0, 7, 0, 24, 0x0903},    {18, 3, 0, 24, 0x0C02}, {2, 7, 0, 0, 0x0003},    {3, 7, 0, 0, 0x0303},
    {4, 7, 0, 0, 0x0603},     {5, 7, 0, 0, 0x0903},   {6, 7, 0, 0, 0x0C03},    {7, 7, 0, 0, 0x0F03},
    {8, 7, 0, 0, 0x1503},     {9, 7, 0, 0, 0x1203},   {10, 7, 0, 0, 0x1803},   {11, 7, 0, 0, 0x1B03},
    {12, 7, 0, 12, 0x0603},   {13, 7, 0, 12, 0x0903}, {14, 7, 0, 8, 0x1A03},   {15, 7, 0, 8, 0x1D03},
    {16, 7, 0, 12, 0x0003},   {17, 7, 0, 12, 0x0303}, {45, 127, 0, 8, 0x0C07}, {46, 127, 0, 8, 0x1307},
    {47, 127, 0, 12, 0x0C07},
};
constexpr uint32_t kWideWord = 8, kWidePacked = 0x000C;   // 12-bit field: unlockFlags
constexpr uint32_t kWideMask = 4095;
constexpr uint32_t kHalfWord = 4, kHalfPacked = 0x0010;   // 16-bit halfword field: unlockPoints

// The byte-for-byte parts: {settings offset, save offset, bytes}.
struct CopiedRange {
    uint32_t settings;
    uint32_t save;
    uint32_t bytes;
};
constexpr uint32_t kWordASave = 180;                      // one word each way: playTimeTotal
constexpr CopiedRange kHalfwords = {offsetof(SettingsRecord, sessionsByTeam), 102,
                                    sizeof(SettingsRecord::sessionsByTeam)};  // copied as halfwords
constexpr CopiedRange kByteRanges[] = {
    {offsetof(SettingsRecord, ranking), 28, sizeof(SettingsRecord::ranking)},
    {offsetof(SettingsRecord, resultHistory), 188,
     sizeof(SettingsRecord::resultHistory) + sizeof(SettingsRecord::todayResults)},
    {offsetof(SettingsRecord, previousRanking), 65, sizeof(SettingsRecord::previousRanking)},
};
constexpr uint32_t kWordBSave = 184;                      // rankingDate
// The ten 12-byte entries of bestTeams: bytes 4..8 go to +1676 (five per entry), bytes 0..3 to +4336 (four per entry).
constexpr uint32_t kEntries = offsetof(SettingsRecord, bestTeams), kEntryBytes = sizeof(RankEntry), kEntryCount = 10;
constexpr uint32_t kEntryTailSave = 1676, kEntryTailAt = 4, kEntryTailBytes = 5;
constexpr uint32_t kEntryHeadSave = 4336, kEntryHeadBytes = 4;

void pack_field(const PackedField& field) {
    const uint32_t value = (load<uint8_t>(kSettingsAddress + field.source) >> field.shift) & field.mask;
    bitfield_store_u32(kSaveBlock + field.word, field.packed, value);
}

void copy_bytes_forward(uint32_t destination, uint32_t source, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; ++i) store<uint8_t>(destination + i, load<uint8_t>(source + i));
}

void copy_halfwords(uint32_t destination, uint32_t source, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes; i += 2) store<uint16_t>(destination + i, load<uint16_t>(source + i));
}

// One bit field read back by the unpack: the field (or, where the compiler read it as a byte, the masked byte) is
// stored into the settings byte at `target`, reduced modulo 5 for the per-port assignments.
constexpr int32_t kAssignmentRange = 5;
uint32_t field(uint32_t word, uint32_t packed) { return bitfield_extract_u32(kSaveBlock + word, packed); }
uint32_t save_byte(uint32_t offset, uint32_t mask) { return load<uint8_t>(kSaveBlock + offset) & mask; }
void set_setting(uint32_t target, uint32_t value) {
    store<uint8_t>(kSettingsAddress + target, static_cast<uint8_t>(value));
}
void set_assignment(uint32_t target, uint32_t value) {
    set_setting(target, static_cast<uint32_t>(game_mod(static_cast<int32_t>(value & 0xFF), kAssignmentRange)));
}

}  // namespace

// save_pack_settings_record @0C112874.
void save_pack_settings_record() {
    for (const PackedField& f : kFieldsBeforeMode) pack_field(f);
    const uint32_t mode = static_cast<uint32_t>(call::match_mode_setting_column3()) & 0xFF;
    bitfield_store_u32(kSaveBlock + kModeWord, kModePacked, mode & kModeMask);
    for (const PackedField& f : kFieldsAfterMode) pack_field(f);
    const uint32_t wide = settings().unlockFlags & kWideMask;
    bitfield_store_u32(kSaveBlock + kWideWord, kWidePacked, wide);
    bitfield_store_u16(kSaveBlock + kHalfWord, kHalfPacked,
                       static_cast<uint32_t>(static_cast<int16_t>(settings().unlockPoints)));

    store<uint32_t>(kSaveBlock + kWordASave, settings().playTimeTotal);
    copy_halfwords(kSaveBlock + kHalfwords.save, kSettingsAddress + kHalfwords.settings, kHalfwords.bytes);
    for (const CopiedRange& r : kByteRanges) {
        copy_bytes_forward(kSaveBlock + r.save, kSettingsAddress + r.settings, r.bytes);
    }
    store<uint32_t>(kSaveBlock + kWordBSave, settings().rankingDate);
    for (uint32_t entry = 0; entry < kEntryCount; ++entry) {
        copy_bytes_forward(kSaveBlock + kEntryTailSave + kEntryTailBytes * entry,
                           kSettingsAddress + kEntries + kEntryBytes * entry + kEntryTailAt, kEntryTailBytes);
    }
    for (uint32_t entry = 0; entry < kEntryCount; ++entry) {
        copy_bytes_forward(kSaveBlock + kEntryHeadSave + kEntryHeadBytes * entry,
                           kSettingsAddress + kEntries + kEntryBytes * entry, kEntryHeadBytes);
    }
}

// save_unpack_settings_record @0C112CA6.
void save_unpack_settings_record() {
    // Per-port assignments (3 bits each), reduced to 0..4.
    set_assignment(2, field(0, 0x0003));
    set_assignment(3, field(0, 0x0303));
    set_assignment(4, field(0, 0x0603));
    set_assignment(5, field(0, 0x0903));
    set_assignment(6, field(0, 0x0C03));
    set_assignment(7, field(0, 0x0F03));
    set_assignment(8, save_byte(1, 7));
    set_assignment(9, field(0, 0x1203));
    set_assignment(10, field(0, 0x1803));
    set_assignment(11, field(0, 0x1B03));
    set_assignment(12, field(12, 0x0603));
    set_assignment(13, field(12, 0x0903));
    set_assignment(14, field(8, 0x1A03));
    set_assignment(15, save_byte(8, 7));
    set_assignment(16, field(12, 0x0003));
    set_assignment(17, field(12, 0x0303));
    call::save_update_record(0u);
    call::save_update_record(1u);

    set_setting(19, save_byte(0, 3));
    set_setting(22, field(16, 0x0006));
    set_setting(26, field(16, 0x0606));
    set_setting(30, save_byte(17, 63));
    set_setting(34, field(16, 0x0C06));
    set_setting(42, field(16, 0x1806));
    set_setting(23, field(20, 0x0C06));
    set_setting(31, field(20, 0x0606));
    set_setting(27, field(24, 0x0306));
    set_setting(35, field(20, 0x0006));
    set_setting(43, save_byte(21, 63));
    set_setting(21, field(12, 0x1303) << 3);
    set_setting(29, field(12, 0x1603));
    set_setting(33, field(12, 0x1C03));
    set_setting(41, field(12, 0x1903));
    set_setting(24, field(24, 0x0003));
    set_setting(44, field(20, 0x1803));
    set_setting(36, field(20, 0x1B03));
    set_setting(45, field(8, 0x0C07));
    set_setting(46, field(8, 0x1307));
    set_setting(47, field(12, 0x0C07));
    settings().unlockFlags = field(kWideWord, kWidePacked) & 0xFFFF;
    settings().unlockPoints = load<uint16_t>(kSaveBlock + kHalfWord);
    set_setting(0, field(24, 0x0903));
    set_setting(18, field(24, 0x0C02));
    set_setting(20, field(kModeWord, kModePacked));

    settings().playTimeTotal = load<uint32_t>(kSaveBlock + kWordASave);
    copy_halfwords(kSettingsAddress + kHalfwords.settings, kSaveBlock + kHalfwords.save, kHalfwords.bytes);
    for (const CopiedRange& r : kByteRanges) {
        copy_bytes_forward(kSettingsAddress + r.settings, kSaveBlock + r.save, r.bytes);
    }
    settings().rankingDate = load<uint32_t>(kSaveBlock + kWordBSave);
    for (uint32_t entry = 0; entry < kEntryCount; ++entry) {
        copy_bytes_forward(kSettingsAddress + kEntries + kEntryBytes * entry + kEntryTailAt,
                           kSaveBlock + kEntryTailSave + kEntryTailBytes * entry, kEntryTailBytes);
    }
    for (uint32_t entry = 0; entry < kEntryCount; ++entry) {
        copy_bytes_forward(kSettingsAddress + kEntries + kEntryBytes * entry,
                           kSaveBlock + kEntryHeadSave + kEntryHeadBytes * entry, kEntryHeadBytes);
    }
}

}  // namespace vs2::game::save

VS2_GAME_FUNCTION(0x0C112874, save_pack_settings_record, game::save::save_pack_settings_record)
VS2_GAME_FUNCTION(0x0C112CA6, save_unpack_settings_record, game::save::save_unpack_settings_record)
