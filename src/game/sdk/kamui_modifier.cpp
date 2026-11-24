// Kamui (libninja): the "another modifier" setting of the region array.
#include "abi.h"
#include "guest.h"

namespace vs2::game::sdk {
namespace {

constexpr uint32_t kShareModifier = 0x0C23A830;       // 1: modifiers share a region (gfx/region_array.cpp)
constexpr uint32_t kModifierFromOpaque = 0x0C23A834;  // the flags last passed with bit 0 set
constexpr uint32_t kDummyPending = 0x0C23A81C;        // dummy objects still to write, one bit per frame parity
constexpr uint32_t kBothParities = 3;
constexpr uint32_t kUseFlag = 1;
constexpr int32_t kStatusOk = 0;
constexpr int32_t kStatusOff = 11;   // the status the original returns when bit 0 is clear

}  // namespace

// kmUseAnotherModifier @0C04B360: with bit 0 of `flags` set, turns the shared modifier region on and records
// `flags`, returning 0; with it clear, turns it off and returns 11. Either way both frame parities get their dummy
// objects written again.
int32_t use_another_modifier(uint32_t flags) {
    int32_t status;
    if ((flags & kUseFlag) != 0) {
        store<uint32_t>(kShareModifier, 1);
        store<uint32_t>(kModifierFromOpaque, flags);
        status = kStatusOk;
    } else {
        store<uint32_t>(kShareModifier, 0);
        status = kStatusOff;
    }
    store<uint32_t>(kDummyPending, kBothParities);
    return status;
}

}  // namespace vs2::game::sdk

VS2_GAME_FUNCTION(0x0C04B360, kmUseAnotherModifier, game::sdk::use_another_modifier)
