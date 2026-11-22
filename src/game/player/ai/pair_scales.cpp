// Scale factors of an AI action pair (tentative name from the original analysis: ai_compute_offset_vectors). The
// pair record holds two sides at +16 (`first`) and +32 (`second`); each side's word +0 points at an action entry
// (code word +0, byte +16, kind byte +17, word +84) and its floats +8 and +12 are scales. The scales start at 1 and
// are adjusted by the kinds and codes of the two entries. Values are the game's constants, several one ulp below
// the decimal they stand for.
#include "abi.h"
#include "guest.h"
#include "math/fsca.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kPairFirst = 16, kPairSecond = 32;
constexpr uint32_t kScaleA = 8, kScaleB = 12;    // floats in a side
constexpr uint32_t kEntryByte16 = 16;            // byte in an action entry
constexpr uint32_t kEntryKind = 17;              // byte in an action entry
constexpr uint32_t kEntryWord84 = 84;            // word in an action entry
constexpr uint32_t kContextMatch = 8;
constexpr uint32_t kMatchSide = 204;             // word
constexpr uint32_t kPlayerSide = 12;             // s8
constexpr uint32_t kPlayerFlag = 13;             // s8

constexpr float kWide = 0x1.ccccccp+0f;          // game value 1.79999995 (0x3FE66666)
constexpr float kNarrow = 0x1.999998p-1f;        // game value 0.799999952 (0x3F4CCCCC)
constexpr float kDouble = 2.0f;
constexpr float kSlightlyWide = 0x1.333332p+0f;  // game value 1.19999993 (0x3F999999)
constexpr float kSlightlyNarrow = 0x1.d70a3cp-1f;  // game value 0.919999957 (0x3F6B851E)
constexpr float kOneAndHalf = 1.5f;
constexpr float kFairlyWide = 0x1.599998p+0f;    // game value 1.3499999 (0x3FACCCCC)
constexpr float kHalf = 0.5f;
constexpr float kTen = 10.0f;
constexpr float kSixTenths = 0x1.333332p-1f;     // game value 0.599999964 (0x3F199999)
constexpr float kThreeTenths = 0x1.333332p-2f;   // game value 0.299999982 (0x3E999999)
constexpr float kTenth = 0x1.999998p-4f;         // game value 0.099999994 (0x3DCCCCCC)

class Side : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t entry() const { return load<uint32_t>(at(0)); }       // +0: action entry
    int32_t code() const { return load<int32_t>(entry()); }         // entry +0: action code
    uint8_t kind() const { return load<uint8_t>(entry() + kEntryKind); }
    float scaleA() const { return load<float>(at(kScaleA)); }       // +8
    float scaleB() const { return load<float>(at(kScaleB)); }       // +12
    void setA(float value) const { store<float>(at(kScaleA), value); }
    void setB(float value) const { store<float>(at(kScaleB), value); }
};

bool code_in(int32_t code, int32_t first, int32_t last) { return code >= first && code <= last; }

bool first_kind_2_or_13(const Side& first) { return first.kind() == 2 || first.kind() == 13; }

// Adjustments by the second entry's kind. Returns false when the original returns at once (kind 15 case).
bool adjust_by_second(const Side& first, const Side& second, uint32_t player, uint32_t ctx) {
    switch (second.kind()) {
        case 23:
            if (code_in(second.code(), 369, 377)) {
                first.setB(kNarrow);
                first.setA(kNarrow);
            }
            return true;
        case 10: {
            const int32_t code = second.code();
            if (code == 351) {
                second.setB(kNarrow);
                first.setB(kNarrow);
            } else if (code == 359) {
                second.setB(kSlightlyWide);
                first.setB(kSlightlyWide);
            } else if (code == 397) {
                second.setB(kDouble);
                first.setB(kDouble);
            }
            // On the player's own side of the match, everything shrinks by 0.8.
            if (load<int8_t>(player + kPlayerFlag) == 0) return true;
            if (load<int32_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide) != load<int8_t>(player + kPlayerSide)) {
                return true;
            }
            first.setA(first.scaleA() * kNarrow);
            first.setB(first.scaleB() * kNarrow);
            second.setA(second.scaleA() * kNarrow);
            second.setB(second.scaleB() * kNarrow);
            return true;
        }
        case 8: second.setB(kDouble); return true;
        case 25:
            if (first_kind_2_or_13(first)) {
                second.setA(kSlightlyNarrow);
                first.setA(kSlightlyNarrow);
            }
            return true;
        case 62: {
            second.setB(kOneAndHalf);
            const int32_t code = second.code();
            if (code == 264) {
                second.setB(kWide);
                second.setA(kDouble);
            } else if (code == 281 || code == 285) {
                second.setA(kDouble);
            } else if (code == 280) {
                second.setA(kDouble);
                second.setB(kDouble);
            } else if (code_in(code, 171, 174)) {
                if (first_kind_2_or_13(first)) {
                    second.setA(kFairlyWide);
                    first.setA(kFairlyWide);
                } else {
                    second.setA(kOneAndHalf);
                }
            } else {
                second.setA(kOneAndHalf);
            }
            return true;
        }
        case 61: {
            const int32_t code = second.code();
            if (code == 282 || code == 283 || code == 284 || code == 278) {
                second.setA(kDouble);
                second.setB(kDouble);
            } else if (code == 268 || code == 269 || code == 270 || code == 261 || code == 262) {
                second.setB(kHalf);
            }
            return true;
        }
        case 15: {
            const uint32_t entry = first.entry();
            if (load<uint8_t>(entry + kEntryByte16) == 2 && load<uint32_t>(entry + kEntryWord84) == 0) {
                second.setA(kNarrow);
                first.setA(kNarrow);
                return false;
            }
            return true;
        }
        default: return true;
    }
}

}  // namespace

// ai_pair_scales @0C066B8A: sets the scales of the pair record `pair` for `player`.
void pair_scales(uint32_t player, uint32_t pair, ContextPointer context) {
    const Side first(pair + kPairFirst);
    const Side second(pair + kPairSecond);
    first.setB(1.0f);
    first.setA(1.0f);
    second.setA(1.0f);
    second.setB(1.0f);
    if (!adjust_by_second(first, second, player, context.address)) return;

    if (second.code() == 455) {
        second.setB(kTen);
        second.setA(kTen);
        first.setB(kTen);
        first.setA(kTen);
    }
    switch (first.kind()) {
        case 14:
            if (code_in(first.code(), 364, 368)) {
                first.setB(kNarrow);
                first.setA(kNarrow);
            }
            return;
        case 15:
            first.setA(kSixTenths);
            first.setB(kSixTenths);
            return;
        default: {
            const int32_t code = first.code();
            if (code_in(code, 401, 412)) {
                second.setB(kThreeTenths);
                second.setA(kThreeTenths);
                first.setB(kThreeTenths);
                first.setA(kThreeTenths);
            } else if (code == 84 || code == 85 || code == 86) {
                first.setA(kWide);
                first.setB(kTenth);
            }
            return;
        }
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C066B8A, ai_pair_scales, game::player::pair_scales)
