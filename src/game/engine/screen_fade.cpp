// The per-frame step of the screen fade (state block 0C2E1F84): a brightness level in -31..31
// that moves by a fixed step each frame and is applied to six sprite layers and to the render
// state's colour word, plus twenty value/step pairs advanced alongside it.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

class FadeState : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kAddress = 0x0C2E1F84;
    uint32_t flags() const { return load<uint32_t>(at(0)); }
    void set_flags(uint32_t v) const { store<uint32_t>(at(0), v); }
    int32_t delay() const { return load<int32_t>(at(4)); }            // frames before the fade starts
    void set_delay(int32_t v) const { store<int32_t>(at(4), v); }
    int32_t frames_left() const { return load<int32_t>(at(8)); }      // frames the fade still runs
    void set_frames_left(int32_t v) const { store<int32_t>(at(8), v); }
    float level_step() const { return load<float>(at(12)); }
    void set_level_step(float v) const { store<float>(at(12), v); }
    float level() const { return load<float>(at(16)); }
    void set_level(float v) const { store<float>(at(16), v); }
    uint32_t track(int k) const { return at(20 + 8 * k); }            // {value, step} float pairs
    float value(int k) const { return load<float>(track(k)); }
    void set_value(int k, float v) const { store<float>(track(k), v); }
    void set_step(int k, float v) const { store<float>(track(k) + 4, v); }
};
constexpr int kTrackCount = 20;

// Fade flags.
constexpr uint32_t kFreezeTracks = 0x8;           // don't advance the twenty tracks
constexpr uint32_t kSkipLowLayers = 0x10;         // leave layers of height <= 4 alone
constexpr uint32_t kSkipHighLayers = 0x20;        // leave layers of height > 4 alone
constexpr uint32_t kKeepRenderColour = 0x100;     // don't touch the render state colour

constexpr float kMaxLevel = 31.0f;
constexpr float kMinLevel = -31.0f;
constexpr float kFullColour = 255.0f;
constexpr uint32_t kFadeStep = 0x0C09005A;        // screen_fade_step (below)

// Sprite layers.
constexpr int32_t kLayerCount = 6;
constexpr uint32_t kLayerInfo = 0x0C12253A;       // sprite_layer_get_field0(layer) -> info record
constexpr uint32_t kLayerInfoHeight = 2;          // halfword
constexpr int32_t kLowLayerHeight = 4;
constexpr uint32_t kSetLayerPosition = 0x0C1226E8;  // sprite_layer_set_position(layer, x, y, z)
constexpr int32_t kSpecialLayer = 4;

// The current object (r14 of the caller) and the scene it points to.
constexpr uint32_t kObjectScene = 52;             // word
constexpr uint32_t kSceneKind = 16;               // halfword
constexpr uint32_t kSceneSubState = 8;            // halfword
constexpr int16_t kKindOnlySpecialLayer = 20;     // only layer 4 follows the fade
constexpr int16_t kKindQuietA = 14, kKindQuietB = 27;  // other layers follow only while sub-state is 0

// Render state colour.
constexpr uint32_t kRenderState = 0x0C361F3C;
constexpr uint32_t kRenderColour = 8;             // word: 0xAARRGGBB
constexpr uint32_t kRenderColourDirty = 2;        // flag bit telling the flush code to send it
constexpr uint32_t kRenderFullRange = 0x8000;     // flag: colours above 192 are allowed
constexpr uint32_t kColourCap = 192;
constexpr uint32_t kOpaque = 0xFF000000;

uint32_t layer_height(int32_t layer) {
    return load<uint16_t>(call_game<uint32_t>(kLayerInfo, layer) + kLayerInfoHeight);
}

bool layer_follows_fade(ContextPointer object, int32_t layer, uint32_t flags_address) {
    const bool low_layer_kept = layer_height(layer) <= kLowLayerHeight &&
                                (load<uint32_t>(flags_address) & kSkipLowLayers) == 0;
    if (!low_layer_kept) {
        // The height is fetched again for this test, as in the original.
        if (layer_height(layer) <= kLowLayerHeight || (load<uint32_t>(flags_address) & kSkipHighLayers)) {
            return false;
        }
    }
    const uint32_t scene = load<uint32_t>(object.address + kObjectScene);
    if (load<int16_t>(scene + kSceneKind) == kKindOnlySpecialLayer && layer != kSpecialLayer) return false;
    const int16_t kind = load<int16_t>(scene + kSceneKind);
    if ((kind == kKindQuietA || kind == kKindQuietB) && layer != kSpecialLayer &&
        load<int16_t>(scene + kSceneSubState) != 0) {
        return false;
    }
    return true;
}

uint32_t clamp_channel(uint32_t value) { return value > kColourCap ? kColourCap : value; }

// Starting a fade. The low three bits of the flags are its mode. Each track gets a distance and its step is set to
// distance / frames, negated where noted; some modes also set the track's value to it:
//   position tracks (0, 4, 8, 12, 16): 1 - target position - value (0.5 for the last group), or the value itself
//     in modes 4 and 5. Steps are negated except in modes 0 and 2; modes 1, 3, 6 and 7 also set the value.
//   colour tracks: 255 - target - value (modes 0 and 1; 0 for the last group) or target + value (2 and 3; 255 for
//     the last group), worked out on the values as unsigned integers; the value itself (4, 5); 0 (6, 7). Steps are
//     negated except in modes 0, 3 and 5; mode 1 sets the value to the distance, modes 3, 6 and 7 to its negation.
// The level starts at 31 (every mode but 4 resets the fade block first; 4 keeps the current level) and steps by
// start / frames, negated except in modes 0, 3 and 5; mode 1 then sets it to 31, modes 3, 6 and 7 to -31.
constexpr uint32_t kModeMask = 7;
constexpr uint32_t kModeKeepLevel = 4;
constexpr uint32_t kFadeReset = 0x0C08F618;   // screen_fade_reset(): clears the block, layers to the origin
constexpr uint32_t kObjectFadeTarget = 36;    // word: record holding the fade's targets
constexpr uint32_t kTargetColours = 12;       // twelve 32-bit colour targets
constexpr uint32_t kTargetPositions = 80;     // four float position targets, eight bytes apart
constexpr uint32_t kStartFrameBytes = 156;    // six saved registers, four float registers, pr and 112 bytes

// Five groups of four tracks: a position track followed by three colour tracks.
constexpr int kGroupCount = 5, kTracksPerGroup = 4;
constexpr int kColourTrackCount = 15;
constexpr int kColourTracks[kColourTrackCount] = {1, 2, 3, 5, 6, 7, 9, 10, 11, 13, 14, 15, 17, 18, 19};
constexpr int kColoursWithTarget = 12;        // the last group has no colour targets
constexpr float kPositionOffset = 1.0f, kLastGroupPosition = 0.5f;
constexpr float kColourZero = 0.0f;

// The compiler's float -> unsigned conversion: values at or above 2^31 (and NaN) are moved down by 2^32 first.
uint32_t float_to_unsigned(float value) {
    float limit = 0x1p31f;
    if (!(limit > value)) {
        limit = limit + limit;
        value = value - limit;
    }
    return op_ftrc(value);
}

// And back: a negative signed conversion is moved up by 2^32.
float unsigned_to_float(uint32_t value) {
    float result = static_cast<float>(static_cast<int32_t>(value));
    if (0.0f > result) result = result + 0x1p32f;
    return result;
}

void set_position_steps(const FadeState& fade, const float (&step)[kGroupCount], bool negate) {
    for (int group = 0; group < kGroupCount; ++group) {
        fade.set_step(kTracksPerGroup * group, negate ? -step[group] : step[group]);
    }
}

}  // namespace

// screen_fade_start @0C08F6A6: sets the fade up as described above for `frames` frames, then runs its first step
// (the original falls through into screen_fade_step).
void screen_fade_start(ContextPointer object, uint32_t flags, int32_t frames) {
    const FadeState fade(FadeState::kAddress);
    const float count = static_cast<float>(frames);
    const uint32_t mode = flags & kModeMask;

    float startLevel;
    if (mode != kModeKeepLevel) {
        const GuestFrame frame(kStartFrameBytes);
        call_game(kFadeReset);
        startLevel = kMaxLevel;
    } else {
        startLevel = fade.level();
    }
    fade.set_level_step(startLevel / count);
    fade.set_flags(flags);
    fade.set_frames_left(frames);

    // Position tracks.
    const bool runsBack = mode == 4 || mode == 5;
    float distance[kGroupCount];
    if (runsBack) {
        for (int group = 0; group < kGroupCount; ++group) distance[group] = fade.value(kTracksPerGroup * group);
    } else {
        const uint32_t target = load<uint32_t>(object.address + kObjectFadeTarget);
        for (int group = 0; group < kGroupCount - 1; ++group) {
            const float position = load<float>(target + kTargetPositions + 8 * group);
            distance[group] = (-position - fade.value(kTracksPerGroup * group)) + kPositionOffset;
        }
        distance[kGroupCount - 1] = kLastGroupPosition;
    }
    float step[kGroupCount];
    for (int group = 0; group < kGroupCount; ++group) step[group] = distance[group] / count;
    if (mode == 0 || mode == 2) {
        set_position_steps(fade, step, false);
    } else {
        if (!runsBack) {
            for (int group = 0; group < kGroupCount; ++group) fade.set_value(kTracksPerGroup * group, distance[group]);
        }
        set_position_steps(fade, step, true);
    }

    // Colour tracks.
    float colour[kColourTrackCount];
    if (mode <= 3) {
        const uint32_t target = load<uint32_t>(object.address + kObjectFadeTarget);
        const bool fromInverse = mode <= 1;
        for (int k = 0; k < kColoursWithTarget; ++k) {
            const uint32_t current = float_to_unsigned(fade.value(kColourTracks[k]));
            const uint32_t goal = load<uint32_t>(target + kTargetColours + 4 * k);
            colour[k] = unsigned_to_float(fromInverse ? 0u - goal - current + 255u : goal + current);
        }
        for (int k = kColoursWithTarget; k < kColourTrackCount; ++k) {
            colour[k] = fromInverse ? kColourZero : kFullColour;
        }
    } else {
        for (int k = 0; k < kColourTrackCount; ++k) colour[k] = runsBack ? fade.value(kColourTracks[k]) : kColourZero;
    }
    const bool stepsForward = mode == 0 || mode == 3 || mode == 5;
    if (!stepsForward) fade.set_level_step(-fade.level_step());
    for (int k = 0; k < kColourTrackCount; ++k) {
        const float colourStep = colour[k] / count;
        fade.set_step(kColourTracks[k], stepsForward ? colourStep : -colourStep);
    }
    if (mode == 1) {
        for (int k = 0; k < kColourTrackCount; ++k) fade.set_value(kColourTracks[k], colour[k]);
        fade.set_level(kMaxLevel);
    } else if (mode == 3 || mode == 6 || mode == 7) {
        for (int k = 0; k < kColourTrackCount; ++k) fade.set_value(kColourTracks[k], -colour[k]);
        fade.set_level(kMinLevel);
    }
    tail_call_game(kFadeStep);
}

void screen_fade_step(ContextPointer object) {
    const FadeState fade(FadeState::kAddress);
    if (fade.delay() != 0) {
        fade.set_delay(fade.delay() - 1);
        return;
    }
    if (fade.frames_left() <= 0) return;

    GuestFrame frame(36);  // six saved registers, fr15, pr and one local
    if ((fade.flags() & kFreezeTracks) == 0) {
        for (int k = 0; k < kTrackCount; ++k) {
            const uint32_t track = fade.track(k);
            store<float>(track, load<float>(track) + load<float>(track + 4));
        }
    }
    fade.set_level(fade.level() + fade.level_step());
    if (kMinLevel > fade.level()) {
        fade.set_level(kMinLevel);
    } else if (fade.level() > kMaxLevel) {
        fade.set_level(kMaxLevel);
    }

    const uint32_t level = op_ftrc(fade.level());
    for (int32_t layer = 0; layer < kLayerCount; ++layer) {
        if (layer_follows_fade(object, layer, fade.address())) {
            call_game(kSetLayerPosition, layer, level, level, level);
        }
    }

    if ((fade.flags() & kKeepRenderColour) == 0) {
        const uint32_t render = kRenderState;
        uint32_t colour = 0;  // a negative level fades to black
        if (!(0.0f > fade.level())) {
            const uint32_t grey = op_ftrc(fade.level() * kFullColour / kMaxLevel);
            colour = (grey << 16 | grey << 8 | grey) | kOpaque;
            if ((load<uint32_t>(render) & kRenderFullRange) == 0) {
                // The original takes the red byte and then the blue byte for both green and blue.
                const uint32_t red = clamp_channel((colour >> 16) & 0xFF);
                const uint32_t green = clamp_channel(colour & 0xFF);
                const uint32_t blue = clamp_channel(colour & 0xFF);
                colour = (colour & kOpaque) | red << 16 | green << 8 | blue;
            }
        }
        store<uint32_t>(render + kRenderColour, colour);
        store<uint32_t>(render, load<uint32_t>(render) | kRenderColourDirty);
    }
    fade.set_frames_left(fade.frames_left() - 1);
}

// Resets the fade block at 0C2E1F84: the first word to -1, the next two to 0, the floats at +12..+172 (every 8 bytes)
// and +16 to 0, and puts sprite layers 0..5 at the origin.
void screen_fade_reset() {
    constexpr uint32_t kBlock = 0x0C2E1F84;
    constexpr uint32_t kSetLayerPosition = 0x0C1226E8;    // sprite_layer_set_position(layer, x, y, z)
    constexpr uint32_t kLayers = 6;
    GuestFrame frame(16);    // r13, r12, r11 and pr
    store<int32_t>(kBlock, -1);
    store<uint32_t>(kBlock + 8, 0);
    store<uint32_t>(kBlock + 4, 0);
    for (uint32_t offset = 172; offset >= 12; offset -= 8) store<float>(kBlock + offset, 0.0f);
    store<float>(kBlock + 16, 0.0f);
    for (uint32_t layer = 0; layer < kLayers; ++layer) call_game(kSetLayerPosition, layer, 0, 0, 0);
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C08F618, screen_fade_reset, game::engine::screen_fade_reset)
VS2_GAME_FUNCTION(0x0C08F6A6, screen_fade_start, game::engine::screen_fade_start)
VS2_GAME_FUNCTION(0x0C09005A, screen_fade_step, game::engine::screen_fade_step)
