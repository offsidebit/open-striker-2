// Host copies of game records and their guest mirrors (the bridge of docs/12 "Order that removes layers").
//
// A record a converted subsystem owns lives in a host object, which that subsystem's native code reads and writes.
// Each write is mirrored at once to the record's guest home, with the original's width, for the code that still
// reads it there (other native subsystems, and the generated originals when the rewrite checker runs them). The
// guest copy is read back on a block's first use, and at every entry of a bridged function while generated
// originals can run besides or instead of the native code (rewrite checker, disabled rewrites): the checker restores
// guest RAM, not the host copies, between its two runs of a function. VS2_BRIDGE_AUDIT=1 checks at every entry that
// nothing else wrote a block's guest home, and reports the first field that changed.
#pragma once
#include <cstdint>
#include <cstring>

#include "guest.h"

namespace vs2::game {

// The guest copies must be read back at every entry (rewrite checker or disabled rewrites).
bool bridge_refresh_every_entry();
// VS2_BRIDGE_AUDIT (or the older VS2_CAMERA_AUDIT) is set.
bool bridge_audit();
// Reports that `field` of `block` changed outside its owner's code before `who` ran.
void bridge_report(const char* block, const char* field, const char* who);

// One field: the host value, mirrored to `Address` on every write.
template <typename T, uint32_t Address>
class Mirrored {
public:
    static constexpr uint32_t kAddress = Address;
    T get() const { return value_; }
    void set(T value) {
        value_ = value;
        store<T>(Address, value);
    }
    void pull() { value_ = load<T>(Address); }
    bool drifted() const {
        const T guest = load<T>(Address);
        return std::memcmp(&guest, &value_, sizeof value_) != 0;
    }

private:
    T value_{};
};

// N consecutive fields of type T from `Address`.
template <typename T, int N, uint32_t Address>
class MirroredArray {
public:
    static constexpr uint32_t kAddress = Address;
    T get(int i) const { return values_[i]; }
    void set(int i, T value) {
        values_[i] = value;
        store<T>(Address + sizeof(T) * static_cast<uint32_t>(i), value);
    }
    void pull() {
        for (int i = 0; i < N; ++i) values_[i] = load<T>(Address + sizeof(T) * static_cast<uint32_t>(i));
    }
    bool drifted() const {
        for (int i = 0; i < N; ++i) {
            const T guest = load<T>(Address + sizeof(T) * static_cast<uint32_t>(i));
            if (std::memcmp(&guest, &values_[i], sizeof guest) != 0) return true;
        }
        return false;
    }

private:
    T values_[N]{};
};

// Entry of a bridged function: `block` (with pull() and drifted() -> field name or nullptr) refreshed as the file
// comment describes.
template <typename Block>
Block& bridge_enter(Block& block, bool& loaded, const char* name, const char* who) {
    if (!loaded || bridge_refresh_every_entry()) {
        block.pull();
        loaded = true;
    } else if (bridge_audit()) {
        if (const char* field = block.drifted()) {
            bridge_report(name, field, who);
            block.pull();
        }
    }
    return block;
}

// The same for a block whose guest home other code may also write between frames (a clear at match set-up, say):
// the guest copy is also read back on the first entry of each new frame (`lastFrame`, initially ~0, holds the last
// one). The audit reports changes found then as "between frames" (expected, and taken over) and changes within a
// frame as for bridge_enter (not expected).
template <typename Block>
Block& bridge_enter_per_frame(Block& block, uint64_t& lastFrame, const char* name, const char* who) {
    const uint64_t frame = ::vs2::g_frames;
    if (lastFrame != frame || bridge_refresh_every_entry()) {
        if (bridge_audit() && lastFrame != ~uint64_t{0} && !bridge_refresh_every_entry()) {
            if (const char* field = block.drifted()) bridge_report(name, field, "the first entry of a frame (between frames)");
        }
        lastFrame = frame;
        block.pull();
    } else if (bridge_audit()) {
        if (const char* field = block.drifted()) {
            bridge_report(name, field, who);
            block.pull();
        }
    }
    return block;
}

}  // namespace vs2::game
