// Choice of an action variant (tentative name from the original analysis: ai_check_special_state). The action
// record's first word points at an action entry whose first word is its code; the result is the entry to use
// instead: entry 0 or one of entries 378..381 of the context's object table (+56), or the original entry. For
// players attached to an object of kind 24 the choice depends on the player's window value (+1184); otherwise on
// fixed code groups. The caller stores the result back into the action record.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextObjects = 56;   // entry table, one word per id
constexpr uint32_t kPlayerObjectId = 68;   // s16
constexpr uint32_t kPlayerWindow = 1184;   // float
constexpr uint32_t kObjectKind = 17;       // byte
constexpr uint8_t kKindWindowed = 24;

// Variants: entry 0 and entries 378 .. 381.
enum Variant : uint32_t { kBase = 0, kFirst = 378, kSecond = 379, kThird = 380, kFourth = 381 };

uint32_t windowed_variant(int32_t code, float window, bool& found) {
    found = true;
    switch (code) {
        case 378:
            if (14.0f > window) return kBase;
            break;
        case 379:
            if (9.0f > window) return kBase;
            if (15.0f > window) return kFirst;
            break;
        case 380:
            if (8.0f > window) return kBase;
            if (12.0f > window) return kFirst;
            if (16.0f > window) return kSecond;
            break;
        case 381:
            if (8.0f > window) return kBase;
            if (10.0f > window) return kFirst;
            if (13.0f > window) return kSecond;
            if (17.0f > window) return kThird;
            break;
        default: break;
    }
    found = false;
    return kBase;  // unused: found is false
}

uint32_t grouped_variant(int32_t code, bool& found) {
    found = true;
    switch (code) {
        case 33:
        case 34:
        case 369:
        case 179:
        case 332:
        case 352:
        case 353:
        case 354:
        case 355:
        case 356:
        case 357:
        case 358: return kBase;
        case 35:
        case 36:
        case 370:
        case 371:
        case 333: return kFirst;
        case 37:
        case 38:
        case 372:
        case 373:
        case 334: return kSecond;
        case 39:
        case 40:
        case 374:
        case 375: return kThird;
        case 41:
        case 376:
        case 377: return kFourth;
        default: found = false; return kBase;  // unused: found is false
    }
}

}  // namespace

// ai_action_variant @0C05CEFA: the action entry `record` should use for `player`.
uint32_t action_variant(uint32_t record, uint32_t player, ContextPointer context) {
    const uint32_t ctx = context.address;
    const int32_t objectId = load<int16_t>(player + kPlayerObjectId);
    const uint32_t object = load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * objectId);
    const int32_t code = load<int32_t>(load<uint32_t>(record));
    bool found;
    uint32_t variant;
    if (load<uint8_t>(object + kObjectKind) == kKindWindowed) {
        variant = windowed_variant(code, load<float>(player + kPlayerWindow), found);
    } else {
        variant = grouped_variant(code, found);
    }
    if (!found) return load<uint32_t>(record);
    return load<uint32_t>(load<uint32_t>(ctx + kContextObjects) + 4 * variant);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C05CEFA, ai_action_variant, game::player::action_variant)
