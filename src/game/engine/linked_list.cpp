// Doubly linked lists: a node has previous (+4) and next (+8) links; a list is a head word and a tail word.
#include <cstdint>
#include "abi.h"
#include "guest.h"
#include "records.h"

namespace vs2::game::engine {
namespace {

// A node of a doubly linked list: +4 "previous", +8 "next".
class ListNode : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t previous() const { return load<uint32_t>(at(4)); }
    uint32_t next() const { return load<uint32_t>(at(8)); }
    void set_previous(uint32_t node) const { store<uint32_t>(at(4), node); }
    void set_next(uint32_t node) const { store<uint32_t>(at(8), node); }
};

}  // namespace

// --- doubly linked lists ---
// A node has two link words: +4 ("previous") and +8 ("next"); a list is a
// head word and a tail word that point at the first and last node.

// Unlinks `node`, fixing up the head/tail words when it was an end.
void list_remove(uint32_t head_word, uint32_t tail_word, uint32_t node_address) {
    const ListNode node(node_address);
    const uint32_t previous = node.previous();
    const uint32_t next = node.next();
    if (previous == 0) {
        store<uint32_t>(head_word, node.next());
    } else {
        ListNode(previous).set_next(node.next());
    }
    if (node.next() == 0) {
        store<uint32_t>(tail_word, node.previous());
    } else {
        ListNode(next).set_previous(node.previous());
    }
}

// Makes `node` the new first element.
void list_insert_front(uint32_t head_word, uint32_t tail_word, uint32_t node_address) {
    const ListNode node(node_address);
    const uint32_t first = load<uint32_t>(head_word);
    if (first == 0) {
        node.set_previous(0);
        node.set_next(0);
        store<uint32_t>(head_word, node_address);
        store<uint32_t>(tail_word, node_address);
    } else {
        node.set_previous(ListNode(first).previous());
        node.set_next(load<uint32_t>(head_word));
        ListNode(first).set_previous(node_address);
        store<uint32_t>(head_word, node_address);
    }
}

// Links `node` in after (or before, by the list's orientation) the existing
// node `anchor`; `head_word` is updated when anchor has no +8 link.
void list_insert_after(uint32_t head_word, uint32_t anchor_address, uint32_t node_address) {
    const ListNode anchor(anchor_address);
    const ListNode node(node_address);
    uint32_t other;
    if (node.next() == 0) {
        store<uint32_t>(head_word, anchor_address);
        anchor.set_previous(node_address);
        other = 0;
    } else {
        const uint32_t linked = node.next();
        ListNode(linked).set_previous(anchor_address);
        anchor.set_previous(node_address);
        other = node.next();
    }
    anchor.set_next(other);
    node.set_next(anchor_address);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C0565F2, util_list_remove_node, game::engine::list_remove)
VS2_GAME_FUNCTION(0x0C0565B2, util_list_insert_front, game::engine::list_insert_front)
VS2_GAME_FUNCTION(0x0C0565D6, util_list_insert_after, game::engine::list_insert_after)
