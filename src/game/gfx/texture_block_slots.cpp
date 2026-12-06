// Binding and releasing the texture slots of an asset's texture block. A block is {entries, count}: 12-byte
// entries whose +0 is a texture id, relative to the base id at *0C1BED3C. Each id has an 8-byte record in the table
// *0C1ABFDC (+0 use count, +4 slot number) and each slot a 60-byte record at *0C1BE578 (+40 kept-loaded flag,
// +44 binding count, +56 slot number while loaded).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kIdBase = 0x0C1BED3C;        // word: id of the asset's first texture
constexpr uint32_t kIdRecords = 0x0C1ABFDC;     // word: 8-byte records per id
constexpr uint32_t kSlotRecords = 0x0C1BE578;   // word: 60-byte slot records
constexpr uint32_t kSlotBytes = 60;
constexpr uint32_t kEntryBytes = 12;
constexpr uint32_t kIdUses = 0, kIdSlot = 4;
constexpr uint32_t kSlotKept = 40, kSlotBindings = 44, kSlotLoaded = 56;

constexpr uint32_t kAllocIndex = 0x0C025230;    // tex_alloc_index() -> slot number
constexpr uint32_t kLoadSlot = 0x0C024F50;      // tex_load_slot(source, slot, palette) with the slot record in r12
constexpr uint32_t kSlotClear = 0x0C025500;     // tex_slot_clear(slot)
constexpr uint32_t kFreeSlot = 0x0C04D908;      // tex_free_slot(record) with r11 = -1
constexpr uint32_t kFreeIndex = 0x0C0252B0;     // tex_free_index(slot)

constexpr uint32_t kNoSlot = 0xFFFFFFFF;

uint32_t id_record(uint32_t id) { return load<uint32_t>(kIdRecords) + 8 * id; }

}  // namespace

// tex_bind_block_slots: for each entry of `block`, takes a slot number for its id when the id has no user yet,
// counts the use, and loads the slot when it has no binding yet: tex_load_slot(sources + 16 * id, slot, palettes +
// 4 * (source +8 >> 2)) with the slot record in r12, then tex_slot_clear(slot) and the record's +56 = slot; then
// counts the binding. Returns the OR of the tex_load_slot results (0 for a null block). MACL is saved and
// restored; every exit leaves T set.
uint32_t bind_block_slots(uint32_t block, uint32_t sources, uint32_t palettes) {
    const SavedMacl savedMacl;
    GuestFrame frame(44);   // r8..r14, pr, macl and two locals
    store<uint32_t>(frame[4], sources);
    store<uint32_t>(frame[0], palettes);
    g_cpu.t = 1;
    if (block == 0) return 0;
    uint32_t loaded = 0;
    uint32_t count = load<uint32_t>(block + 4);
    uint32_t entry = load<uint32_t>(block);
    if (count == 0) return loaded;
    for (;;) {
        const uint32_t id = load<uint32_t>(entry);
        const uint32_t index = load<uint32_t>(kIdBase) + id;
        if (load<uint32_t>(load<uint32_t>(kIdRecords) + 8 * index) == 0) {
            const PushedWords pushed{id_record(index) + kIdSlot};
            const uint32_t slotNumber = call_game<uint32_t>(kAllocIndex);
            store<uint32_t>(load<uint32_t>(pushed[0]), slotNumber);
        }
        const uint32_t uses = id_record(index) + kIdUses;
        store<uint32_t>(uses, load<uint32_t>(uses) + 1);
        const uint32_t slot = load<uint32_t>(id_record(index) + kIdSlot);
        const uint32_t record = multiply_32(slot, kSlotBytes) + load<uint32_t>(kSlotRecords);
        if (load<uint32_t>(record + kSlotBindings) == 0) {
            const uint32_t source = id * 16 + load<uint32_t>(frame[4]);
            const uint32_t palette = ((load<uint32_t>(source + 8) >> 2) << 2) + load<uint32_t>(frame[0]);
            {
                const LentRegister slotRecord(12, record);
                loaded |= call_game<uint32_t>(kLoadSlot, source, slot, palette);
            }
            call_game(kSlotClear, slot);
            store<uint32_t>(record + kSlotLoaded, slot);
        }
        store<uint32_t>(record + kSlotBindings, load<uint32_t>(record + kSlotBindings) + 1);
        entry += kEntryBytes;
        g_cpu.t = --count == 0;
        if (g_cpu.t) break;
        loop_back_edge(0x0C03C9FA);
    }
    return loaded;
}

// tex_release_block_slots: the reverse for each entry of `block`: an id in use drops one use; at zero its slot is
// released - freed with tex_free_slot (r11 = -1) unless kept loaded, its binding count cleared, +56 set to -1,
// its slot number freed (tex_free_index) and the id's slot set to -1. Returns 1 when a tex_free_slot returned
// non-zero, else 0. MACL is saved and restored; every exit leaves T set.
uint32_t release_block_slots(uint32_t block) {
    const SavedMacl savedMacl;
    GuestFrame frame(44);   // r8..r14, pr, macl; frame[0] the entry pointer, frame[4] the result
    store<uint32_t>(frame[4], 0);
    g_cpu.t = 1;
    if (block == 0) return 0;
    store<uint32_t>(frame[0], load<uint32_t>(block));
    uint32_t count = load<uint32_t>(block + 4);
    if (count != 0) {
        for (;;) {
            const uint32_t index = load<uint32_t>(load<uint32_t>(frame[0])) + load<uint32_t>(kIdBase);
            if (load<uint32_t>(load<uint32_t>(kIdRecords) + 8 * index) > 0) {
                const uint32_t uses = id_record(index) + kIdUses;
                store<uint32_t>(uses, load<uint32_t>(uses) - 1);
                if (load<uint32_t>(id_record(index) + kIdUses) == 0) {
                    const uint32_t slot = load<uint32_t>(id_record(index) + kIdSlot);
                    const uint32_t offset = multiply_32(slot, kSlotBytes);
                    if (load<uint32_t>(load<uint32_t>(kSlotRecords) + offset + kSlotKept) == 0) {
                        const LentRegister noSlot(11, kNoSlot);
                        const uint32_t failed =
                            call_game<uint32_t>(kFreeSlot, load<uint32_t>(kSlotRecords) + offset);
                        if (failed != 0) store<uint32_t>(frame[4], 1);
                    }
                    store<uint32_t>(load<uint32_t>(kSlotRecords) + offset + kSlotBindings, 0);
                    store<uint32_t>(load<uint32_t>(kSlotRecords) + offset + kSlotLoaded, kNoSlot);
                    call_game(kFreeIndex, slot);
                    store<uint32_t>(id_record(index) + kIdSlot, kNoSlot);
                }
            }
            store<uint32_t>(frame[0], load<uint32_t>(frame[0]) + kEntryBytes);
            if (--count == 0) break;
            loop_back_edge(0x0C03CAD0);
        }
    }
    g_cpu.t = 1;
    return load<uint32_t>(frame[4]);
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03C9C0, tex_bind_block_slots, game::gfx::bind_block_slots)
VS2_GAME_FUNCTION(0x0C03CAA0, tex_release_block_slots, game::gfx::release_block_slots)
