// One-time initialisation of graphics-side tables: the Kamui interrupt state, the effect slot table and the
// animation slot descriptors.
#include "abi.h"
#include "gfx/records.h"
#include "guest.h"

namespace vs2::game::gfx {

// Registers the PVR interrupt handler (0C058710) with Kamui and clears the interrupt bookkeeping: four flags, the
// nine-word event block at 0C23AB64, two more words, and the five per-list words at 0C23AB64 + 44.
void kamui_init_state() {
    constexpr uint32_t kRegisterPhIntHandler = 0x0C058CC0;   // kmiRegisterPhIntHandler(handler)
    constexpr uint32_t kInterruptHandler = 0x0C058710;
    constexpr uint32_t kFlags[] = {0x0C23A848, 0x0C23A90C, 0x0C23A9D4, 0x0C23A9D8};
    constexpr uint32_t kEventBlock = 0x0C23AB64, kEventWords = 9;
    constexpr uint32_t kWordA = 0x0C23ABB4, kWordB = 0x0C23AB60;
    constexpr uint32_t kListWords = kEventBlock + 44, kListCount = 5;
    {
        GuestFrame frame(4);   // saved pr
        call_game(kRegisterPhIntHandler, kInterruptHandler);
    }
    for (const uint32_t flag : kFlags) store<uint32_t>(flag, 0);
    for (uint32_t i = 0; i < kEventWords; ++i) store<uint32_t>(kEventBlock + 4 * i, 0);
    store<uint32_t>(kWordA, 0);
    store<uint32_t>(kWordB, 0);
    constexpr uint32_t kListLoop = 0x0C057A5C;   // the original's loop head (a safe point on each back-edge)
    for (uint32_t i = 0; i < kListCount; ++i) {
        store<uint32_t>(kListWords + 4 * i, 0);
        if (i + 1 < kListCount) loop_back_edge(kListLoop);
    }
}

// Sets up the 56 effect slots (80-byte records at 0C2E3128): each record's address goes into the slot pointer
// table at 0C2E4428 and the record is initialised by 0C092AD2(record, index). The halfword at 0C2E45E4 is set to
// 0x4000 first.
void effect_init_table() {
    constexpr uint32_t kHalfword = 0x0C2E45E4;
    constexpr uint16_t kInitialValue = 0x4000;
    constexpr uint32_t kRecords = 0x0C2E3128, kRecordBytes = 80;
    constexpr uint32_t kSlotPointers = 0x0C2E4428;
    constexpr int32_t kSlotCount = 56;
    constexpr uint32_t kInitRecord = 0x0C092AD2;
    constexpr uint32_t kFrameBytes = 24;   // saved r9-r13 and pr
    store<uint16_t>(kHalfword, kInitialValue);
    GuestFrame frame(kFrameBytes);
    for (int32_t slot = 0; slot < kSlotCount; ++slot) {
        const uint32_t record = static_cast<uint32_t>(slot) * kRecordBytes + kRecords;
        store<uint32_t>(kSlotPointers + 4 * static_cast<uint32_t>(slot), record);
        call_game(kInitRecord, record, slot);
    }
}

// Fills an animation slot descriptor from its kind (+20, 0..3): resource id (+24), frame count (+4) and the two
// data addresses (+12, +16). Any other kind is left as it is. Then the time (+8) is reset to 0 and two global
// counters are cleared.
void anim_slot_setup(uint32_t slot) {
    struct KindSetup {
        uint32_t resource, frames, data, table;
    };
    static constexpr KindSetup kKinds[] = {
        {28842, 207, 0x0C2DDFE4, 0x0C13FE64},
        {28843, 95, 0x0C2E003C, 0x0C1404DC},
        {28844, 47, 0x0C2E0F14, 0x0C1407D4},
        {28845, 47, 0x0C2E166C, 0x0C14094C},
    };
    constexpr uint32_t kKindCount = 4;
    constexpr uint32_t kCounterA = 0x0C2DDF50, kCounterB = 0x0C2DDF48;
    const AnimSlot record(slot);
    const uint32_t kind = record.kind();
    if (kind < kKindCount) {
        const KindSetup& setup = kKinds[kind];
        record.set_resource(setup.resource);
        record.set_point_count(setup.frames);
        record.set_points(setup.data);
        record.set_targets(setup.table);
    }
    record.set_time(0.0f);
    store<uint32_t>(kCounterA, 0);
    store<uint32_t>(kCounterB, 0);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C057A20, kamui_init_state, game::gfx::kamui_init_state)
VS2_GAME_FUNCTION(0x0C09273A, effect_init_table, game::gfx::effect_init_table)
VS2_GAME_FUNCTION(0x0C0CB0A4, anim_slot_setup, game::gfx::anim_slot_setup)
