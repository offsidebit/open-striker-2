// Relocation of a model's node tree inside a loaded asset block (relocate_asset_block, asset_blocks.cpp): every
// pointer field still holding an offset (nonzero and below the block's base address) gets the base added. A node
// has its mesh at +4, its first child at +44 and its next sibling at +48; a mesh has two pointers (+4, +12) and
// four floats (+16..+28) that are scaled by 0.1 when the node's mesh is relocated.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kSelf = 0x0C123A50;          // this function: children are relocated by a recursive call
constexpr uint32_t kSiblingLoop = 0x0C123A5A;
constexpr uint32_t kNodeMesh = 4, kNodeChild = 44, kNodeSibling = 48;
constexpr uint32_t kMeshPointerA = 4, kMeshPointerB = 12;
constexpr uint32_t kMeshScaled[] = {16, 20, 24, 28};
constexpr float kScale = 0x1.999998p-4f;        // 0.1 as the game stores it (0x3DCCCCCC)

// True when the word at `field` is an offset still to relocate (nonzero and below `base`, unsigned).
bool needs_relocation(uint32_t field, uint32_t base) {
    return load<uint32_t>(field) != 0 && load<uint32_t>(field) < base;
}

}  // namespace

// engine_recalc_scale_0_1 @0C123A50: relocates node `node` against `base`, its children (recursively, through the
// original's entry point) and its following siblings (in a loop). Every field is reloaded from memory at each
// use, as the original does.
void model_node_relocate(uint32_t node, uint32_t base) {
    GuestFrame frame(12);   // r13, r14 and pr
    for (;;) {
        if (needs_relocation(node + kNodeMesh, base)) {
            store<uint32_t>(node + kNodeMesh, load<uint32_t>(node + kNodeMesh) + base);
            if (needs_relocation(load<uint32_t>(node + kNodeMesh) + kMeshPointerA, base)) {
                const uint32_t mesh = load<uint32_t>(node + kNodeMesh);
                store<uint32_t>(mesh + kMeshPointerA, load<uint32_t>(mesh + kMeshPointerA) + base);
            }
            if (needs_relocation(load<uint32_t>(node + kNodeMesh) + kMeshPointerB, base)) {
                const uint32_t mesh = load<uint32_t>(node + kNodeMesh);
                store<uint32_t>(mesh + kMeshPointerB, load<uint32_t>(mesh + kMeshPointerB) + base);
            }
            for (const uint32_t offset : kMeshScaled) {
                const uint32_t field = load<uint32_t>(node + kNodeMesh) + offset;
                store<float>(field, load<float>(field) * kScale);
            }
        }
        if (needs_relocation(node + kNodeChild, base)) {
            const uint32_t child = load<uint32_t>(node + kNodeChild) + base;
            store<uint32_t>(node + kNodeChild, child);
            call_game(kSelf, child, base);
        }
        if (!needs_relocation(node + kNodeSibling, base)) return;
        const uint32_t sibling = load<uint32_t>(node + kNodeSibling) + base;
        store<uint32_t>(node + kNodeSibling, sibling);
        node = sibling;
        loop_back_edge(kSiblingLoop);
    }
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C123A50, engine_recalc_scale_0_1, game::engine::model_node_relocate)
