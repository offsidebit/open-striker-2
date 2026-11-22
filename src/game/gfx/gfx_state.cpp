// Small setters of the graphics library's fixed state blocks (context block, register shadows, per-entry
// tables). The meaning of most fields is only known from how the setters use them, so the fields are named after
// their offsets.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"
#include "rc_runtime.h"

namespace vs2::game::gfx {
namespace {

// --- Graphics context block (filled by gfx_setup_ctx_block) -------------------

constexpr uint32_t kContextSubBlockFirst = 0x0C1AC09C;
constexpr uint32_t kContextSubBlockSecond = 0x0C1AC0C4;

constexpr int32_t kContextDefaultSize = 96;            // +0: size of the block
constexpr int32_t kContextDefaultWidth = 640;          // +16: default frame width
constexpr uint32_t kContextBuffer = 0x0C1BAF20;        // +32
constexpr uint32_t kContextAddressA = 0xACC00000;      // +36: uncached address
constexpr uint32_t kContextSizeB = 0x00100000;         // +40: 1 MiB
constexpr float kContextDefaultA = 70.0f;              // +44
constexpr float kContextDefaultB = 5.0f;               // +48
constexpr float kContextDefaultC = 25.0f;              // +52

// --- Register shadows ------------------------------------------------------------

// Shadow words of the polygon/TA control registers. The setters edit the shadow; a later pass writes the registers.
constexpr uint32_t kShadowWord0Mask = 0xF8FFFFFF;      // clears bits 24..26 of word 0
constexpr uint32_t kShadowWord8Mask = 0x03FFFFFF;      // clears bits 26..31 of word 8
constexpr uint32_t kShadowWord0Set = 0x02000000;       // set in word 0 when the control argument is zero
constexpr uint32_t kShadowWord8SetZero = 0x94000000;   // set in word 8 when the control argument is zero
constexpr uint32_t kShadowWord8SetNonZero = 0x20000000;  // set in word 8 otherwise

constexpr uint32_t kSourceWord8Keep = 0x38000000;

constexpr uint32_t kModeFlags = 0x0C1AC414;            // bit 0 is set by gfx_enable_flag_1
constexpr uint32_t kPairA = 0x0C1AC420, kPairB = 0x0C1AC424;
constexpr uint32_t kTablePointer = 0x0C18A788;
constexpr uint32_t kContextWordB = 0x0C18A790;

// --- Per-entry table (176-byte entries) --------------------------------------------

constexpr uint32_t kEntryMaskWord = 0x0C18A78C;        // one bit per entry

// --- Luminance colour -----------------------------------------------------------

constexpr uint32_t kColorBlock = 0x0C1AD1B4;   // a Float4: luminance, then red, green, blue
// Luminance weights as the game stores them; its 0.3 is 0x3E999999, one ulp below 0.3f.
constexpr float kLumaGreen = 0.59f, kLumaRed = 0x1.333332p-2f, kLumaBlue = 0.11f;

}  // namespace

// Fills the context block with its defaults; `param` is stored at +28.
void gfx_setup_ctx_block(uint32_t param) {
    const GfxContext context(GfxContext::kAddress);
    context.set_size(kContextDefaultSize);
    context.set_change_flags(0);
    context.set_sub_pointer_first(kContextSubBlockFirst);
    context.set_sub_pointer_second(kContextSubBlockSecond);
    context.set_sub_block(context.sub_block_address());
    context.set_word_0x0c(2);
    context.set_width(kContextDefaultWidth);
    context.set_word_0x14(0);
    context.set_word_0x18(0);
    context.set_pointer(param);
    context.set_buffer(kContextBuffer);
    context.set_uncached_address(kContextAddressA);
    context.set_buffer_size(kContextSizeB);
    context.set_float_0x2c(kContextDefaultA);
    context.set_float_0x30(kContextDefaultB);
    context.set_float_0x34(kContextDefaultC);
    context.set_float_0x38(0.0f);
    context.set_float_0x3c(0.0f);
    context.set_latency(0);
    context.set_counter(3);
    context.set_counter_b(0);
}

void gfx_set_ctx_ptr(uint32_t pointer) { GfxContext(GfxContext::kAddress).set_pointer(pointer); }

void gfx_set_table_ptr(uint32_t pointer) { store<uint32_t>(kTablePointer, pointer); }

// Stores the control argument at +20 of the register shadow and rewrites the flag fields of words 0 and 8
// from it: zero selects one pair of flags, non-zero another.
void gfx_set_flag_ctrl(uint32_t control) {
    const RegisterShadow shadow(RegisterShadow::kAddress);
    shadow.set_control_argument(control);
    shadow.set_word_0x00(shadow.word_0x00() & kShadowWord0Mask);
    shadow.set_word_0x08(shadow.word_0x08() & kShadowWord8Mask);
    if (control != 0) {
        shadow.set_word_0x08(shadow.word_0x08() | kShadowWord8SetNonZero);
    } else {
        shadow.set_word_0x00(shadow.word_0x00() | kShadowWord0Set);
        shadow.set_word_0x08(shadow.word_0x08() | kShadowWord8SetZero);
    }
}

// Packs flag bits of the block at ControlSource into word 12 of the register shadow.
void gfx_pack_control_word() {
    const ControlSource source(ControlSource::kAddress);
    const uint32_t flags = source.flags();
    const uint32_t word8 = source.word_0x08();
    const uint32_t word28 = source.word_0x1c();
    const uint32_t packed = ((flags & 1) << 31) | ((flags & 8) << 27) | (word8 & kSourceWord8Keep) |
                            ((~flags & 4) << 24) | ((flags & 16) << 21) | (word28 >> 3);
    RegisterShadow(RegisterShadow::kAddress).set_packed_control(packed);
}

void gfx_enable_flag_1() { store<uint32_t>(kModeFlags, load<uint32_t>(kModeFlags) | 1); }

void gfx_set_pair(uint32_t first, uint32_t second) {
    store<uint32_t>(kPairA, first);
    store<uint32_t>(kPairB, second);
}

void gfx_set_multi_record_mode_word(uint32_t value) { store<uint32_t>(kContextWordB, value); }

// Entry `entry` of the 176-byte table: sets its halfword at +2.
void gfx_set_entry_flag(uint32_t entry, uint32_t value) {
    TableEntry(TableEntry::kAddress + entry * TableEntry::kBytes).set_flag_0x02(static_cast<uint16_t>(value));
}

// Copies four words from `source` into the entry's words +20..+32.
void gfx_store_vec4(uint32_t entry, uint32_t source) {
    const TableEntry table_entry(TableEntry::kAddress + entry * TableEntry::kBytes);
    const Float4 words(source);
    table_entry.set_vector_word(0, words.x_bits());
    table_entry.set_vector_word(1, words.y_bits());
    table_entry.set_vector_word(2, words.z_bits());
    table_entry.set_vector_word(3, words.w_bits());
}

// Stores the halfword `value` at the start of entry `entry` and sets (value != 0) or clears (value == 0) the
// entry's bit in the entry mask word.
void gfx_set_slot_mask(int32_t entry, uint32_t value) {
    TableEntry(TableEntry::kAddress + static_cast<uint32_t>(entry) * TableEntry::kBytes)
        .set_flag_0x00(static_cast<uint16_t>(value));
    const uint32_t bit = op_shad(1, static_cast<uint32_t>(entry));
    store<uint32_t>(kEntryMaskWord, load<uint32_t>(kEntryMaskWord) | bit);
    if (value == 0) store<uint32_t>(kEntryMaskWord, load<uint32_t>(kEntryMaskWord) ^ bit);
}

// Copies four floats (an unused first value, then red, green and blue) from `source` to the colour block and
// replaces the first word of the block with the luminance of the colour. The first value of the source is
// overwritten, and the sum is accumulated in this order: 0.59 g, then 0.3 r, then 0.11 b.
void gfx_set_color_luma(uint32_t source) {
    const Float4 in(source), colour(kColorBlock);
    const float words[4] = {in.x(), in.y(), in.z(), in.w()};
    colour.set_x(words[0]);
    colour.set_y(words[1]);
    colour.set_z(words[2]);
    colour.set_w(words[3]);
    float sum = words[2] * kLumaGreen;
    sum = kLumaRed * words[1] + sum;
    sum = kLumaBlue * words[3] + sum;
    colour.set_x(sum);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C0262B0, gfx_setup_ctx_block, game::gfx::gfx_setup_ctx_block)
VS2_GAME_FUNCTION(0x0C026320, gfx_set_ctx_ptr, game::gfx::gfx_set_ctx_ptr)
VS2_GAME_FUNCTION(0x0C027AA0, gfx_set_table_ptr, game::gfx::gfx_set_table_ptr)
VS2_GAME_FUNCTION(0x0C027B80, gfx_set_flag_ctrl, game::gfx::gfx_set_flag_ctrl)
VS2_GAME_FUNCTION(0x0C027C30, gfx_pack_control_word, game::gfx::gfx_pack_control_word)
VS2_GAME_FUNCTION(0x0C027E20, gfx_enable_flag_1, game::gfx::gfx_enable_flag_1)
VS2_GAME_FUNCTION(0x0C027E40, gfx_set_pair, game::gfx::gfx_set_pair)
VS2_GAME_FUNCTION(0x0C0281F0, gfx_set_multi_record_mode_word, game::gfx::gfx_set_multi_record_mode_word)
VS2_GAME_FUNCTION(0x0C028360, gfx_set_entry_flag, game::gfx::gfx_set_entry_flag)
VS2_GAME_FUNCTION(0x0C028380, gfx_set_color_luma, game::gfx::gfx_set_color_luma)
VS2_GAME_FUNCTION(0x0C0283D0, gfx_store_vec4, game::gfx::gfx_store_vec4)
VS2_GAME_FUNCTION(0x0C0284B0, gfx_set_slot_mask, game::gfx::gfx_set_slot_mask)
