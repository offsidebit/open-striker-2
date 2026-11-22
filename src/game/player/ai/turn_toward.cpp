// AI turn of a player toward its wanted heading (tentative name from the original analysis:
// ai_orient_toward_target). `ai` holds the wanted heading (u16 +184), a turn direction byte (+196: 1 or -1) and a
// turn rate (word +188); `player` holds the current heading (word +44). The bounds helper fills two triples (limit
// word, step word, divisor float) for the two turn directions; the rate grows by step / divisor + 9 up to the limit
// and the heading moves by the rate, or snaps to the wanted heading when the remaining gap is within one step.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kAiEntity = 0;             // word: entity whose word +84 is a turn speed
constexpr uint32_t kEntitySpeed = 84;
constexpr uint32_t kAiWanted = 184;           // u16: wanted heading
constexpr uint32_t kAiRate = 188;             // word: current turn rate
constexpr uint32_t kAiDirection = 196;        // s8: 1 or -1
constexpr uint32_t kPlayerFlags = 24;         // word: bit 1 reverses the entity's speed sign
constexpr uint32_t kPlayerHeading = 44;       // word
constexpr uint32_t kPlayerTurning = 13;       // s8

constexpr uint32_t kBoundsByType = 0x0C067E10;  // ai_bounds_by_type(ai, player, out bounds)
constexpr uint32_t kTripleSame = 16, kTripleOpposite = 28;  // frame offsets of the two triples
constexpr uint32_t kTripleStep = 4, kTripleDivisor = 8;

int32_t sign_of(int32_t value) { return value >= 0 ? 1 : -1; }

// Low 16 bits of |value| (negation wraps, as on the SH-4).
uint32_t magnitude16(int32_t value) {
    const uint32_t bits = static_cast<uint32_t>(value);
    return (value >= 0 ? bits : 0u - bits) & 0xFFFF;
}

}  // namespace

// ai_turn_toward @0C067C74: one turning step of `player` for `ai`.
void turn_toward(uint32_t ai, uint32_t player) {
    constexpr int32_t kFastSpeed = 4095;
    constexpr float kRateBase = 9.0f;
    GuestFrame frame(64);  // four saved registers, the return address, MACL and ten local words
    const int32_t gap = static_cast<int16_t>(load<int16_t>(ai + kAiWanted) - load<uint32_t>(player + kPlayerHeading));
    const int32_t gapSign = gap >= 0 ? 1 : -1;
    call_game<void>(kBoundsByType, ai, player, frame[kTripleSame]);

    // Pick the turn direction: from the entity's speed when it is fast, else toward the wanted heading.
    if (load<int8_t>(player + kPlayerTurning) == 0 || load<int8_t>(ai + kAiDirection) == 0) {
        const uint32_t entity = load<uint32_t>(ai + kAiEntity);
        store<uint32_t>(frame[0], entity);
        if (magnitude16(load<int32_t>(entity + kEntitySpeed)) >= static_cast<uint32_t>(kFastSpeed)) {
            const int32_t speed = load<int32_t>(load<uint32_t>(ai + kAiEntity) + kEntitySpeed);
            const uint32_t speedBits = static_cast<uint32_t>(speed);
            const int32_t signedSpeed = static_cast<int32_t>(
                ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0 ? 0u - speedBits : speedBits);
            store<int8_t>(ai + kAiDirection, static_cast<int8_t>(sign_of(signedSpeed)));
        } else {
            store<int8_t>(ai + kAiDirection, static_cast<int8_t>(sign_of(gap)));
        }
    }

    if ((load<uint32_t>(player + kPlayerHeading) & 0xFFFF) == load<uint16_t>(ai + kAiWanted)) return;

    // Same direction as the gap: first triple, else the second; copied into locals as the original does.
    const int32_t direction = static_cast<int32_t>(static_cast<uint32_t>(load<int8_t>(ai + kAiDirection)) *
                                                   static_cast<uint32_t>(gapSign));
    const uint32_t triple = frame[direction > 0 ? kTripleSame : kTripleOpposite];
    store<uint32_t>(frame[4], load<uint32_t>(triple));
    store<uint32_t>(frame[4] + kTripleStep, load<uint32_t>(triple + kTripleStep));
    store<float>(frame[4] + kTripleDivisor, load<float>(triple + kTripleDivisor));

    const int32_t step = load<int32_t>(frame[4] + kTripleStep);
    const float increment = static_cast<float>(step) / load<float>(frame[4] + kTripleDivisor) + kRateBase;
    store<uint32_t>(ai + kAiRate, load<uint32_t>(ai + kAiRate) + op_ftrc(increment));
    if (magnitude16(load<int32_t>(ai + kAiRate)) > magnitude16(load<int32_t>(frame[4] + kTripleStep))) {
        store<uint32_t>(ai + kAiRate, load<uint32_t>(frame[4] + kTripleStep));
    }

    if (!(magnitude16(gap) > magnitude16(load<int32_t>(ai + kAiRate)))) {
        store<uint32_t>(player + kPlayerHeading, load<uint16_t>(ai + kAiWanted));
        return;
    }
    // Unsigned 16x16 products (mulu.w) of the direction, the gap sign and the rate's magnitude.
    const uint32_t factor = (static_cast<uint32_t>(direction) & 0xFFFF) * (static_cast<uint32_t>(gapSign) & 0xFFFF);
    const int32_t rate = load<int32_t>(ai + kAiRate);
    const uint32_t rateMagnitude = rate >= 0 ? static_cast<uint32_t>(rate) : 0u - static_cast<uint32_t>(rate);
    const uint32_t delta = (rateMagnitude & 0xFFFF) * (factor & 0xFFFF);
    store<uint32_t>(player + kPlayerHeading, (load<uint32_t>(player + kPlayerHeading) + delta) & 0xFFFF);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C067C74, ai_turn_toward, game::player::turn_toward)
