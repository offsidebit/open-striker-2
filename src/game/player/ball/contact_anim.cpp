// Animation choice for touching the ball from a point: the direction from the point to the ball, relative to the AI
// record's heading, falls into one of nine sectors (map_cell_lookup_pair), and the sector picks a 16-bit entry of the
// animation key's sector table. An entry holds an animation id in its top ten bits and a mirror flag in bit 0.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kFindKey = 0x0C0ED7B2;       // player_anim_find_key_for_contact(ai + 628, player, descriptor, 0)
constexpr uint32_t kSectorLookup = 0x0C0E1684;  // map_cell_lookup_pair(angle, &sector, &word)

constexpr uint32_t kAiRecord = 3328;            // player word
constexpr uint32_t kAiKeys = 628;               // AI record: the key list handed to the key search
constexpr uint32_t kAiHeading = 680;            // AI record, s16
constexpr uint32_t kCtxObjectTable = 56;        // context word: the descriptor table
constexpr uint32_t kTableDescriptor = 16;       // its fifth entry, handed to the key search
constexpr uint32_t kKeySectors = 24;            // key: nine 16-bit sector entries
constexpr uint32_t kSectorCount = 9;
constexpr uint32_t kWorldBall = 14488;          // world word: the ball's current sample
constexpr uint32_t kSampleX = 8, kSampleZ = 16;
constexpr uint32_t kEntryAnimField = 10;        // bitfield: offset 0, width 10 (taken from the top of the entry)

}  // namespace

// Returns the animation id for touching the ball from (x, z) and stores the entry's mirror flag (0 or 1) to
// *mirrorOut. Sectors beyond the ninth use the first entry.
uint32_t ball_contact_anim_for_point(uint32_t player, uint32_t mirrorOut, float x, float z, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 40;  // three registers, the return address and six local words
    constexpr uint32_t kLocalFirst = 0, kLocalSector = 4, kLocalWord = 8, kLocalWorld = 12, kLocalX = 16, kLocalZ = 20;
    const GuestFrame frame(kFrameBytes);
    const MatchContext ctx(context);
    store<uint32_t>(frame[kLocalFirst], player);
    store<float>(frame[kLocalX], x);
    store<float>(frame[kLocalZ], z);
    const uint32_t ai = load<uint32_t>(load<uint32_t>(frame[kLocalFirst]) + kAiRecord);
    const uint32_t descriptor = load<uint32_t>(load<uint32_t>(context.address + kCtxObjectTable) + kTableDescriptor);
    const uint32_t key =
        call_game<uint32_t>(kFindKey, ai + kAiKeys, load<uint32_t>(frame[kLocalFirst]), descriptor, 0u);
    const uint32_t sectors = key + kKeySectors;

    const uint32_t world = ctx.world();
    const uint32_t routine = load<uint32_t>(context.address);  // the context's direction routine (dx, dz)
    store<uint32_t>(frame[kLocalWorld], world);
    const uint32_t ball = load<uint32_t>(world + kWorldBall);
    store<uint32_t>(frame[kLocalFirst], ball);
    const float dz = load<float>(ball + kSampleZ) - load<float>(frame[kLocalZ]);
    const float dx = load<float>(ball + kSampleX) - load<float>(frame[kLocalX]);
    const int32_t direction = static_cast<int16_t>(call_game<int32_t>(routine, dx, dz));
    const int32_t relative = static_cast<int16_t>(direction - load<int16_t>(ai + kAiHeading));
    call_game<void>(kSectorLookup, relative, frame[kLocalSector], frame[kLocalWord]);

    const uint32_t sector = load<uint8_t>(frame[kLocalSector]);
    const uint32_t entry = sectors + 2 * (sector < kSectorCount ? sector : 0);
    const uint32_t anim = bitfield_extract_s16(entry, kEntryAnimField);
    store<uint32_t>(mirrorOut, static_cast<uint32_t>(load<int8_t>(entry)) & 1);
    return anim & 0xFFFF;
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0B5226, ball_contact_anim_for_point, game::player::ball_contact_anim_for_point)
