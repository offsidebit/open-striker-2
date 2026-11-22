// Option globals: the option handle and the packed option bits, and the two
// readers of system-configuration bytes kept by the boot ROM in low P1 memory.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::match {

// option_set_handle: stores a non-null handle in the global at 0C18A5B0 and returns
// 0; a null handle is refused with -1 and leaves the global alone. What the
// handle refers to is not established.
int32_t set_option_handle(uint32_t handle) {
    constexpr uint32_t kOptionHandle = 0x0C18A5B0;
    if (handle == 0) return -1;
    store<uint32_t>(kOptionHandle, handle);
    return 0;
}

// option_pack_flags: mirrors two option bytes of the settings block at
// 0C2DBD9C into bits 0 and 1 of the byte at 0C1A08DC (the other bits are kept).
void pack_option_flags() {
    constexpr uint32_t kSettings = 0x0C2DBD9C;
    constexpr uint32_t kOption0 = kSettings + 0x6C0;     // 0C2DC45C -> bit 0
    constexpr uint32_t kOption1 = kSettings + 0x102C;    // 0C2DCDC8 -> bit 1
    constexpr uint32_t kPackedFlags = 0x0C1A08DC;

    const auto mirror = [](uint32_t option, uint8_t bit) {
        const uint8_t flags = load<uint8_t>(kPackedFlags);
        const bool on = load<int8_t>(option) != 0;
        store<uint8_t>(kPackedFlags, static_cast<uint8_t>(on ? flags | bit : flags & ~bit));
    };
    mirror(kOption0, 0x01);
    mirror(kOption1, 0x02);
}


namespace {

constexpr uint32_t kOptionHandle = 0x0C18A5B0;       // u32, set by option_set_handle
constexpr uint32_t kConfigSync = 0x0C03737C;         // sys_cfg_sync_flash_block5(mode, handle): -1 on failure
constexpr int32_t kFailed = -1;

// Both readers first clear the output, then refuse to run without a handle or
// when refreshing the configuration block fails. The refresh is handed the
// handle in its second argument register: the original leaves it there from
// the null test, and the refresh passes it on to the port-slot opener, which
// stores and reads it back.
bool refresh_config(uint32_t out) {
    store<int32_t>(out, 0);
    const uint32_t handle = load<uint32_t>(kOptionHandle);
    if (handle == 0) return false;
    return call_game<int32_t>(kConfigSync, 0u, handle) != kFailed;
}

}  // namespace

// option_read_flag_7e: the boot ROM's configuration byte at 8C00007E, which
// holds 0 or 1, copied to *out. Any other value, a null pointer, a missing
// handle or a failed refresh give -1.
int32_t read_config_flag(uint32_t out) {
    constexpr uint32_t kFlag = 0x8C00007E;    // s8
    GuestFrame frame(8);                      // saved r14, pr
    if (out == 0) return kFailed;
    if (!refresh_config(out)) return kFailed;
    const int8_t flag = load<int8_t>(kFlag);
    if (flag == 0) {
        store<int32_t>(out, 0);
        return 0;
    }
    if (flag != 1) return kFailed;
    store<int32_t>(out, 1);
    return 0;
}

// option_read_language: the language byte at 8C00007D copied to *out. When it
// is unset (-1) the Katana default is asked for instead; that answer is a
// character code ('0' + language) - converted by the original with a tiny leaf
// (0C023DCE, code - '0') - and -1 there selects language 1.
int32_t read_language(uint32_t out) {
    constexpr uint32_t kLanguage = 0x8C00007D;              // s8
    constexpr uint32_t kGetDefaultLanguage = 0x0C023E32;    // syCfgGetDefaultLanguage(out)
    constexpr int8_t kUnset = -1;
    constexpr int32_t kNoDefault = -1;
    constexpr int32_t kFallbackLanguage = 1;
    constexpr int32_t kDigitZero = 48;                      // '0'
    GuestFrame frame(12);                                   // saved r14, pr, one local word
    if (out == 0) return kFailed;
    if (!refresh_config(out)) return kFailed;
    const int8_t language = load<int8_t>(kLanguage);
    if (language != kUnset) {
        store<int32_t>(out, language);
        return 0;
    }
    // The original still holds the raw byte in the second argument register here.
    const uint32_t answer = frame[0];
    call_game(kGetDefaultLanguage, answer, static_cast<int32_t>(language));
    if (load<int32_t>(answer) == kNoDefault) {
        store<int32_t>(out, kFallbackLanguage);
    } else {
        store<int32_t>(out, static_cast<int32_t>(load<uint32_t>(answer) - kDigitZero));
    }
    return 0;
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C023D04, option_set_handle, game::match::set_option_handle)
VS2_GAME_FUNCTION(0x0C119102, option_pack_flags, game::match::pack_option_flags)
VS2_GAME_FUNCTION(0x0C023D56, option_read_flag_7e, game::match::read_config_flag)
VS2_GAME_FUNCTION(0x0C023DD4, option_read_language, game::match::read_language)
