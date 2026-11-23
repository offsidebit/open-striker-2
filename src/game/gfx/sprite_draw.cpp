// Drawing one scaled, rotated 2D sprite: the texture descriptor's polygon words are set up from the sprite's flags
// and blend mode, and the header and the four-corner sprite vertex go to the tile accelerator through the store
// queues.
//
// The port wraps the call (src/port/widescreen.cpp keeps sprites at their 4:3 size under --widescreen) and then
// runs this.
#include <cstring>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"
#include "ta.h"

namespace vs2::game::gfx {
namespace {

// The sprite record handed to gfx_draw_sprite.
class Sprite : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t texture() const { return load<int32_t>(at(0)); }      // +0: texture reference (index of the index table)
    float depth() const { return load<float>(at(12)); }           // +12: depth; the vertices get 1 / depth
    float scale_x() const { return load<float>(at(16)); }         // +16/+20: scale of the texture's size
    float scale_y() const { return load<float>(at(20)); }
    float u0() const { return load<float>(at(24)); }              // +24/+28: texture coordinates of the first corner
    float v0() const { return load<float>(at(28)); }
    float u1() const { return load<float>(at(32)); }              // +32/+36: and of the opposite corner
    float v1() const { return load<float>(at(36)); }
    uint32_t angle() const { return load<uint32_t>(at(40)); }     // +40: rotation, 1/65536 turn
    float alpha() const { return load<float>(at(44)); }           // +44: opacity
    int32_t blend_mode() const { return load<int32_t>(at(48)); }  // +48: 0 opaque, 2/4 translucent/punch-through;
    //      also the display list (-1: by translucency)
    uint32_t flags() const { return load<uint32_t>(at(52)); }  // +52: see the kFlag constants
};

// Sprite flags (+52). Bits 0..3 are the anchor (gfx_sprite_quad_corners).
constexpr uint32_t kFlagMirrorU = 0x10;  // u runs from the opposite corner
constexpr uint32_t kFlagKeepV = 0x20;  // v is used as given (otherwise flipped)
constexpr uint32_t kFlagTextureMask = kFlagMirrorU | kFlagKeepV;
constexpr int32_t kFlagDepthCompareShift = 8;  // bits 8..10: depth compare mode, 0 = the default below
constexpr int32_t kFlagDepthCompareMask = 7;
constexpr uint32_t kFlagFog = 0x800;  // clear: the polygon is drawn without fog
constexpr uint32_t kFlagBilinear = 0x1000;
constexpr uint32_t kFlagTinted = 0x2000;  // colour from kTintColour instead of white
constexpr uint32_t kFlagUserClipMask = 0xC000;  // bits 14..15: 2 = clip inside, 3 = clip outside the user tile
constexpr uint32_t kFlagUserClipInside = 0x8000, kFlagUserClipOutside = 0xC000;
constexpr uint32_t kFlagSuperSample = 0x10000;

// A 32-byte texture descriptor: the polygon header words of the texture, prepared here for this sprite.
class TextureDescriptor : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr int32_t kBytesShift = 5;  // 32 bytes
    uint32_t control() const { return load<uint32_t>(at(0)); }  // +0: parameter control word
    void set_control(uint32_t v) const { store<uint32_t>(at(0), v); }
    uint32_t isp() const { return load<uint32_t>(at(4)); }  // +4: ISP/TSP instruction word
    void set_isp(uint32_t v) const { store<uint32_t>(at(4), v); }
    uint32_t tsp() const { return load<uint32_t>(at(8)); }  // +8: TSP instruction word
    void set_tsp(uint32_t v) const { store<uint32_t>(at(8), v); }
    uint32_t texture_control() const { return load<uint32_t>(at(12)); }  // +12: texture control word
    uint32_t colour() const { return load<uint32_t>(at(16)); }  // +16: packed ARGB base colour
    void set_colour(uint32_t v) const { store<uint32_t>(at(16), v); }
    int16_t translucent_flag() const { return load<int16_t>(at(20)); }  // +20: non-zero: drawn translucent
    float width() const { return load<float>(at(24)); }  // +24/+28: texture size
    float height() const { return load<float>(at(28)); }
};

// Parameter control word: bits 24..26 the display list, bits 16..17 the user clip mode.
constexpr uint32_t kControlKeepMask = 0xF8FCFFFF;
constexpr uint32_t kControlTranslucentList = 0x02000000, kControlPunchThroughList = 0x04000000;
constexpr uint32_t kControlClipInside = 0x00020000, kControlClipOutside = 0x00030000;
// ISP/TSP instruction word: bits 29..31 the depth compare mode.
constexpr uint32_t kIspKeepMask = 0x1FFFFFFF;
constexpr int32_t kIspDepthCompareShift = 29, kDefaultDepthCompare = 4;
// TSP instruction word: blend instructions (bits 24..31), fog (22..23), use alpha (20), ignore texture alpha (19),
// filter (13..14), super-sampling (12).
constexpr uint32_t kTspKeepMask = 0x03278FFF;
constexpr uint32_t kTspNoFog = 0x00800000, kTspBilinear = 0x00002000, kTspSuperSample = 0x00001000;
constexpr uint32_t kTspPunchThroughBlend = 0x94100000;  // source alpha / inverse source alpha, use alpha
constexpr uint32_t kTspUseAlpha = 0x00100000;
constexpr uint32_t kTspOpaqueBlend = 0x20080000;  // one / zero, texture alpha ignored
constexpr uint32_t kTranslucentPatternFlip = 0xFC;
constexpr int32_t kTspBlendShift = 24;

constexpr int32_t kBlendOpaque = 0, kBlendTranslucent = 2, kBlendPunchThrough = 4, kBlendByTranslucency = -1;
constexpr int32_t kOpaqueList = 0, kTranslucentList = 2;

// Texture pool (texture_pool.cpp).
constexpr uint32_t kTextureCount = 0x0C1B16E0;  // word: number of texture references
constexpr uint32_t kTextureIndices = 0x0C1B16DC;  // word: address of the s16 texture index per reference
constexpr uint32_t kDescriptors = 0x0C1B16EC;  // word: address of the 32-byte texture descriptors
constexpr int32_t kTextureNotLoaded = -1;

constexpr uint32_t kScreenScaleX = 0x0C1B16F0, kScreenScaleY = 0x0C1B16F4;  // corner units per viewport size
constexpr uint32_t kViewportWidth = 0x0C18A8B4, kViewportHeight = 0x0C18A8B8;
constexpr uint32_t kTintColour = 0x0C18A900;  // three floats: R, G, B
constexpr uint32_t kTranslucentPattern = 0x0C18A610;  // word: blend instructions of translucent sprites
constexpr uint32_t kHeaderMasks = 0x0C1BED74;  // words ORed into every control word and TSP word
constexpr uint32_t kListAddresses = 0x0C20F398;  // word: address of the per-list TA addresses

constexpr uint32_t kSin = 0x0C0276B0, kCos = 0x0C027130;  // math_sin_u16 / math_cos_u16(angle)
constexpr uint32_t kQuadCorners = 0x0C02D004;  // gfx_sprite_quad_corners(sprite, xs, ys, sx, sy, sin, cos)
constexpr uint32_t kPackColour = 0x0C02D100;  // gfx_pack_color_argb(a, r, g, b)
constexpr uint32_t kScaleLoop = 0x0C02C9EC;  // the original's corner-scaling loop

// Store queues (store_queue.cpp): QACR0/1 take the target's top address bits, the queues are written at
// 0xE0000000 + the low bits and sent with `pref`.
constexpr uint32_t kQueueAreaControl0 = 0xFF000038, kQueueAreaControl1 = 0xFF00003C;
constexpr uint32_t kQueueAddressMask = 0x03FFFFFF, kStoreQueueArea = 0xE0000000, kQueueAreaShift = 24;
constexpr uint32_t kStoreQueueBytes = 32;
constexpr uint32_t kListAddressKeepMask = 0xFC000000;
constexpr uint32_t kQueueAreaMask = 0x1C;   // the bits of QACR that select the external area
constexpr uint32_t kTileAcceleratorBegin = 0x10000000, kTileAcceleratorEnd = 0x10800000;

constexpr uint32_t kVertexParameterWord = 0xFFFFFFFF;
constexpr uint32_t kTextureTag = 0x53500000;  // ORed with the texture index into the vertex's unused word
constexpr uint32_t kCoordinateHigh = 0xFFFF0000;
constexpr int32_t kCoordinateShift = 16;
constexpr uint32_t kCorners = 4;

}  // namespace

// Draws `spriteAddress`. Returns -1 when its texture reference is beyond the pool, 0 otherwise (also when the
// texture is not loaded, which draws nothing).
int32_t draw_sprite(uint32_t spriteAddress) {
    vector_unit::require_single_moves("gfx_draw_sprite entered with FPSCR.SZ=1");
    constexpr int32_t kNoSuchTexture = -1;
    // Saved r8 and pr, then 124 bytes of locals: the corners' x at +88 and y at +72.
    constexpr uint32_t kFrameBytes = 8 + 124, kCornerX = 88, kCornerY = 72;
    constexpr float kHalf = 0.5f;
    GuestFrame frame(kFrameBytes);
    const Sprite sprite(spriteAddress);

    if (sprite.texture() >= load<int32_t>(kTextureCount)) return kNoSuchTexture;
    const int32_t texture =
        load<int16_t>(load<uint32_t>(kTextureIndices) + (static_cast<uint32_t>(sprite.texture()) << 1));
    if (texture == kTextureNotLoaded) return 0;
    const TextureDescriptor descriptor(load<uint32_t>(kDescriptors) +
                                       (static_cast<uint32_t>(texture) << TextureDescriptor::kBytesShift));

    float alpha = 0.0f;
    bool translucent;
    const int32_t blendMode = sprite.blend_mode();
    if (blendMode == kBlendOpaque) {
        translucent = false;
    } else if (blendMode == kBlendTranslucent || blendMode == kBlendPunchThrough) {
        alpha = sprite.alpha();
        translucent = true;
    } else {
        alpha = sprite.alpha();
        translucent = 1.0f > alpha || descriptor.translucent_flag() != 0;
    }

    // Half the texture's scaled size, and the four corners in screen units.
    const float scaleX = descriptor.width() * sprite.scale_x() * kHalf;
    const float scaleY = descriptor.height() * sprite.scale_y() * kHalf;
    const float inverseDepth = 1.0f / sprite.depth();
    const float sine = call_game<float>(kSin, sprite.angle());
    const float cosine = call_game<float>(kCos, sprite.angle());
    const uint32_t xs = frame[kCornerX], ys = frame[kCornerY];
    call_game(kQuadCorners, spriteAddress, xs, ys, scaleX, scaleY, sine, cosine);
    const float toScreenX = load<float>(kScreenScaleX) * load<float>(kViewportWidth);
    const float toScreenY = load<float>(kScreenScaleY) * load<float>(kViewportHeight);
    for (uint32_t corner = 0; corner < kCorners; ++corner) {
        loop_back_edge(kScaleLoop);
        store<float>(xs + 4 * corner, load<float>(xs + 4 * corner) * toScreenX);
        store<float>(ys + 4 * corner, load<float>(ys + 4 * corner) * toScreenY);
    }

    // The polygon words, from the sprite's flags and blend mode.
    descriptor.set_control(descriptor.control() & kControlKeepMask);
    descriptor.set_isp(descriptor.isp() & kIspKeepMask);
    descriptor.set_tsp(descriptor.tsp() & kTspKeepMask);
    if ((sprite.flags() & kFlagFog) == 0) descriptor.set_tsp(descriptor.tsp() | kTspNoFog);
    if (sprite.flags() & kFlagBilinear) descriptor.set_tsp(descriptor.tsp() | kTspBilinear);
    if (sprite.flags() & kFlagSuperSample) descriptor.set_tsp(descriptor.tsp() | kTspSuperSample);
    int32_t depthCompare = (static_cast<int32_t>(sprite.flags()) >> kFlagDepthCompareShift) & kFlagDepthCompareMask;
    if (depthCompare == 0) depthCompare = kDefaultDepthCompare;
    descriptor.set_isp(descriptor.isp() | static_cast<uint32_t>(depthCompare) << kIspDepthCompareShift);
    if (translucent) {
        if (sprite.blend_mode() == kBlendPunchThrough) {
            descriptor.set_tsp(descriptor.tsp() | kTspPunchThroughBlend);
            descriptor.set_control(descriptor.control() | kControlPunchThroughList);
        } else {
            const uint32_t blend = (load<uint32_t>(kTranslucentPattern) ^ kTranslucentPatternFlip) << kTspBlendShift;
            descriptor.set_tsp(descriptor.tsp() | (blend | kTspUseAlpha));
            descriptor.set_control(descriptor.control() | kControlTranslucentList);
        }
    } else {
        descriptor.set_tsp(descriptor.tsp() | kTspOpaqueBlend);
        alpha = 1.0f;
    }
    uint32_t colour;
    if (sprite.flags() & kFlagTinted) {
        colour = call_game<uint32_t>(kPackColour, alpha, load<float>(kTintColour), load<float>(kTintColour + 4),
                                     load<float>(kTintColour + 8));
    } else {
        colour = call_game<uint32_t>(kPackColour, alpha, 1.0f, 1.0f, 1.0f);
    }
    descriptor.set_colour(colour);

    // Texture coordinates of corners A (u0, v0), B (u1, v0) and C (u1, v1), as 16-bit floats (the top halves).
    const uint32_t textureFlags = sprite.flags() & kFlagTextureMask;
    float u0 = sprite.u0(), u1 = sprite.u1();
    if (textureFlags & kFlagMirrorU) {
        u0 = 1.0f - u0;
        u1 = 1.0f - u1;
    }
    float v0 = sprite.v0(), v1 = sprite.v1();
    if (!(textureFlags & kFlagKeepV)) {
        v0 = 1.0f - v0;
        v1 = 1.0f - v1;
    }
    const uint32_t clip = sprite.flags() & kFlagUserClipMask;
    if (clip == kFlagUserClipInside) {
        descriptor.set_control(descriptor.control() | kControlClipInside);
    } else if (clip == kFlagUserClipOutside) {
        descriptor.set_control(descriptor.control() | kControlClipOutside);
    }
    const uint32_t u0High = float_bits(u0) & kCoordinateHigh, u1High = float_bits(u1) & kCoordinateHigh;
    const uint32_t v0High = float_bits(v0) >> kCoordinateShift, v1High = float_bits(v1) >> kCoordinateShift;

    int32_t list = sprite.blend_mode();
    if (list == kBlendByTranslucency) list = translucent ? kTranslucentList : kOpaqueList;
    const uint32_t listAddress = load<uint32_t>(load<uint32_t>(kListAddresses) + static_cast<uint32_t>(list) * 4);
    const uint32_t areaBits = listAddress >> kQueueAreaShift;
    store<uint32_t>(kQueueAreaControl0, areaBits);
    store<uint32_t>(kQueueAreaControl1, areaBits);
    uint32_t queue = (listAddress & kQueueAddressMask) | kStoreQueueArea;

    // The sprite as the tile accelerator will see it, for the renderer: the header's words, the quad and its
    // texture coordinates. The header goes out with the rest of the queue as it was: its offset colour is the
    // queue's stale sixth word.
    TaSprite native;
    native.control = descriptor.control() | load<uint32_t>(kHeaderMasks);
    native.isp = descriptor.isp();
    native.tsp = descriptor.tsp() | load<uint32_t>(kHeaderMasks + 4);
    native.texture = descriptor.texture_control();
    native.baseColour = descriptor.colour();
    native.offsetColour = 0;   // the header's sixth word is stale queue content, unused by the renderer
    for (uint32_t corner = 0; corner < kCorners; ++corner) {
        native.x[corner] = load<float>(xs + 4 * corner);
        native.y[corner] = load<float>(ys + 4 * corner);
        if (corner + 1 < kCorners) native.depth[corner] = inverseDepth;
    }
    native.uv[0] = v0High | u0High;
    native.uv[1] = v0High | u1High;
    native.uv[2] = v1High | u1High;
    const uint32_t flushQueue = (areaBits & kQueueAreaMask) << kQueueAreaShift;
    const uint32_t destination = flushQueue | (queue & kQueueAddressMask & ~(kStoreQueueBytes - 1));
    const bool toTileAccelerator = destination >= kTileAcceleratorBegin && destination < kTileAcceleratorEnd;
    const bool submitNatively = ta_native_enabled();
    const bool nativeToFifo = submitNatively && toTileAccelerator;
    const bool nativeToRam = submitNatively && ta_ram_destination(destination);
    if (nativeToFifo) ta_native_sprite_direct(native);
    if (nativeToRam) ta_native_run_sprite(destination, native);
    if (nativeToFifo || nativeToRam) {
        // Submitted as values: no store-queue words, only the list pointer moves past the three blocks.
        queue += kStoreQueueBytes * kTaSpriteBlocks;
    } else {
        // The header: five words (the rest of the queue goes out as it was).
        store<uint32_t>(queue + 0, descriptor.control() | load<uint32_t>(kHeaderMasks));
        store<uint32_t>(queue + 4, descriptor.isp());
        store<uint32_t>(queue + 8, descriptor.tsp() | load<uint32_t>(kHeaderMasks + 4));
        store<uint32_t>(queue + 12, descriptor.texture_control());
        store<uint32_t>(queue + 16, descriptor.colour());
        mem_pref(queue);
        queue += kStoreQueueBytes;

        // The sprite vertex (two queues): corners A, B, C with x, y, 1/depth, corner D with x, y, then the texture
        // coordinates.
        store<uint32_t>(queue + 0, kVertexParameterWord);
        for (uint32_t corner = 0; corner < kCorners; ++corner) {
            const uint32_t out = queue + 4 + 12 * corner;
            store<uint32_t>(out, load<uint32_t>(xs + 4 * corner));
            store<uint32_t>(out + 4, load<uint32_t>(ys + 4 * corner));
            if (corner + 1 < kCorners) store<float>(out + 8, inverseDepth);
        }
        store<uint32_t>(queue + 48, static_cast<uint32_t>(texture) | kTextureTag);
        store<uint32_t>(queue + 52, v0High | u0High);
        store<uint32_t>(queue + 56, v0High | u1High);
        store<uint32_t>(queue + 60, v1High | u1High);
        mem_pref(queue);
        queue += kStoreQueueBytes;
        mem_pref(queue);
        queue += kStoreQueueBytes;
    }

    // The list's TA address moves past the sprite (its top bits are kept).
    const uint32_t entry = load<uint32_t>(kListAddresses) + static_cast<uint32_t>(list) * 4;
    store<uint32_t>(entry, (load<uint32_t>(entry) & kListAddressKeepMask) | (queue & kQueueAddressMask));
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION_BEHIND_PORT(0x0C02C858, gfx_draw_sprite, game::gfx::draw_sprite)
