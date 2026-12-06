// A model's texture command stream: a sequence of 16-bit commands at +12 of each node's texture record, run over
// the node tree. The low byte of a command is its opcode (a command <= 0 ends the stream):
//   0             nothing
//   2..7          a texture descriptor follows (its length in the next halfword); the one before it is finished
//                 first (defaults applied, the flag bits set). The descriptor gets the background mode in bits 16-17
//                 and, if a slot is pending, that slot's attributes.
//   8, 11         skip one halfword
//   9             slot index: merged into the open descriptor, else kept pending
//   10            table index and a halfword patched with the low half of the table entry's first word
//   12..21, 24..  skip a block (its unsigned length in the next halfword)
//   1, 22, 23, 30 and above: error (-1).
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kTextureBase = 0x0C1BED3C;      // word added to every slot's texture reference
constexpr uint32_t kBackgroundMode = 0x0C18A618;   // two-bit mode word, into descriptor bits 16-17
constexpr uint32_t kModeBits = 0xFFFCFFFF;
constexpr uint32_t kFlagsSet = 0xD;                 // descriptor +0 bits set when it is finished
constexpr uint32_t kWord8Keep = 0xFFFFFF3F, kWord8Set = 0xC0;   // descriptor +8 bits 6-7 set when finished
constexpr uint32_t kEntryBytes = 12;                // slot and table entries
constexpr uint32_t kOpcodeCount = 30;
constexpr int32_t kNoSlot = -1;

constexpr uint32_t kApplyDefaults = 0x0C0255E0;     // tex_apply_default_attr(descriptor)
constexpr uint32_t kMergeSlot = 0x0C0252E0;         // tex_merge_slot_attr_into_descriptor(descriptor, reference)
constexpr uint32_t kRunCommands = 0x0C03C7A0;       // gfx_run_texture_commands (below)
constexpr uint32_t kWalkTree = 0x0C03C960;          // gfx_walk_command_tree (below)

uint32_t sign_extended(int16_t value) { return static_cast<uint32_t>(static_cast<int32_t>(value)); }

void finish_descriptor(uint32_t descriptor) {
    call_game(kApplyDefaults, descriptor);
    store<uint32_t>(descriptor, load<uint32_t>(descriptor) | kFlagsSet);
    store<uint32_t>(descriptor + 8, (load<uint32_t>(descriptor + 8) & kWord8Keep) | kWord8Set);
}

}  // namespace

// gfx_run_texture_commands: runs the command stream of `record` with the slot entries (the pointer at `slots`) and
// the patch table (the pointer at `table`), either pointer may be null. Returns 0 at the end of the stream, -1 on a
// bad opcode. The original keeps seven registers, pr and two locals on the stack (40 bytes).
int32_t gfx_run_texture_commands(uint32_t record, uint32_t slots, uint32_t table) {
    GuestFrame frame(40);
    const uint32_t slotEntries = slots != 0 ? load<uint32_t>(slots) : 0;
    const uint32_t tableEntries = table != 0 ? load<uint32_t>(table) : 0;
    store<uint32_t>(frame[4], tableEntries);
    uint32_t descriptor = 0;
    int32_t pendingSlot = kNoSlot;
    uint32_t command = load<uint32_t>(record + 12);
    for (;;) {
        const int16_t word = load<int16_t>(command);
        command += 2;
        if (word <= 0) {
            if (descriptor != 0) finish_descriptor(descriptor);
            return 0;
        }
        const uint32_t opcode = static_cast<uint32_t>(word) & 0xFF;
        if (opcode >= kOpcodeCount) return -1;
        switch (opcode) {
            case 0:
                break;
            case 1: case 22: case 23:
                return -1;
            case 2: case 3: case 4: case 5: case 6: case 7: {
                if (descriptor != 0) finish_descriptor(descriptor);
                const uint32_t length = sign_extended(load<int16_t>(command));
                command += 2;
                descriptor = command;
                uint32_t bits = load<uint32_t>(descriptor) & kModeBits;
                store<uint32_t>(descriptor, bits);
                bits |= load<uint32_t>(kBackgroundMode) << 16;
                store<uint32_t>(descriptor, bits);
                command += length;
                if (pendingSlot >= 0) {
                    call_game(kMergeSlot, descriptor, load<uint32_t>(kTextureBase) + static_cast<uint32_t>(pendingSlot));
                    descriptor = 0;
                }
                break;
            }
            case 8: case 11:
                command += 2;
                break;
            case 9: {
                const uint32_t entry = sign_extended(load<int16_t>(command)) * kEntryBytes + slotEntries;
                command += 2;
                store<uint32_t>(frame[0], entry);
                if (descriptor == 0) {
                    pendingSlot = load<int32_t>(entry);
                } else {
                    call_game(kMergeSlot, descriptor, load<uint32_t>(entry) + load<uint32_t>(kTextureBase));
                    pendingSlot = kNoSlot;
                    descriptor = 0;
                }
                break;
            }
            case 10: {
                const uint32_t entry = sign_extended(load<int16_t>(command)) * kEntryBytes + tableEntries;
                command += 4;
                store<uint16_t>(command, static_cast<uint16_t>(load<uint32_t>(entry)));
                command += 2;
                break;
            }
            default:   // 12..21, 24..29
                command += 2 + load<uint16_t>(command);
                break;
        }
        loop_back_edge(0x0C03C7DC);
    }
}

// gfx_walk_command_tree: runs the texture commands of `node`'s record (+4) and of its children (+44, recursively)
// and siblings (+48, in a loop). The original keeps three registers and pr on the stack.
void gfx_walk_command_tree(uint32_t node, uint32_t slots, uint32_t table) {
    GuestFrame frame(16);
    for (;;) {
        if (load<uint32_t>(node + 4) != 0) call_game(kRunCommands, load<uint32_t>(node + 4), slots, table);
        if (load<uint32_t>(node + 44) != 0) call_game(kWalkTree, load<uint32_t>(node + 44), slots, table);
        node = load<uint32_t>(node + 48);
        if (node == 0) return;
        loop_back_edge(0x0C03C96E);
    }
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C03C7A0, gfx_run_texture_commands, game::gfx::gfx_run_texture_commands)
VS2_GAME_FUNCTION(0x0C03C960, gfx_walk_command_tree, game::gfx::gfx_walk_command_tree)
