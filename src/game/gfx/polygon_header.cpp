// The graphics library's render-state packer: turns the fields of a vertex context into the four words of a
// PowerVR polygon header kept in the same record - parameter control word (+144), ISP/TSP instruction word (+148),
// TSP word (+152) and texture control word (+156). The context's first word is a change mask: only the fields whose
// bit is set are packed into their header bits, all other header bits are kept. Field names follow the header bits
// they land in.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kConvertUvSize = 0x0C04E700;    // kmiConvertUVnum(texels) -> 3-bit size code
constexpr uint32_t kFilterCodes = 0x0C12B4A0;      // u32[4]: header code of each filter mode
constexpr uint32_t kDefaultStripLength = 0x0C23A838;   // word used when the context does not give one
constexpr uint32_t kModifierVolumeFlag = 0x0C18ABFC;   // word: parameter control bit 6 for shadowed polygons

// The vertex context (only the fields packed here).
class VertexContext : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t changes() const { return load<uint32_t>(at(0)); }              // which fields to pack
    uint32_t parameter_kind() const { return load<uint32_t>(at(4)); }       // 0/1 polygon, 2 sprite
    uint32_t list_type() const { return load<uint32_t>(at(8)); }            // bit 0 also gates bit 6 below
    uint32_t colour_type() const { return load<uint32_t>(at(12)); }
    uint32_t uv_16bit() const { return load<uint32_t>(at(16)); }
    uint32_t depth_compare() const { return load<uint32_t>(at(20)); }
    uint32_t culling() const { return load<uint32_t>(at(24)); }
    uint32_t shading() const { return load<uint32_t>(at(32)); }             // bit 0 gouraud, bit 1 textured
    uint32_t shadow() const { return load<uint32_t>(at(36)); }
    uint32_t z_write_disable() const { return load<uint32_t>(at(40)); }
    uint32_t src_alpha_mode() const { return load<uint32_t>(at(44)); }
    uint32_t dst_alpha_mode() const { return load<uint32_t>(at(48)); }
    uint32_t src_select() const { return load<uint32_t>(at(52)); }
    uint32_t dst_select() const { return load<uint32_t>(at(56)); }
    uint32_t fog_mode() const { return load<uint32_t>(at(60)); }
    uint32_t offset_colour() const { return load<uint32_t>(at(64)); }
    uint32_t use_alpha() const { return load<uint32_t>(at(68)); }
    uint32_t ignore_texture_alpha() const { return load<uint32_t>(at(72)); }
    uint32_t clamp_uv() const { return load<uint32_t>(at(76)); }
    uint32_t flip_uv() const { return load<uint32_t>(at(80)); }
    uint32_t filter_mode() const { return load<uint32_t>(at(84)); }         // index into kFilterCodes
    uint32_t super_sample() const { return load<uint32_t>(at(88)); }
    uint32_t mipmap_d_adjust() const { return load<uint32_t>(at(92)); }
    uint32_t texture_shading() const { return load<uint32_t>(at(96)); }
    uint32_t colour_clamp() const { return load<uint32_t>(at(100)); }
    uint32_t palette_bank() const { return load<uint32_t>(at(104)); }
    uint32_t texture() const { return load<uint32_t>(at(108)); }            // texture descriptor or 0
    uint32_t options() const { return load<uint32_t>(at(160)); }  // bits 29..30, see parameter control bit 6
    uint32_t cache_bypass() const { return load<uint32_t>(at(180)); }
    uint32_t strip_length() const { return load<uint32_t>(at(184)); }
    uint32_t user_clip() const { return load<uint32_t>(at(188)); }

    // The packed polygon header.
    uint32_t parameter_control() const { return load<uint32_t>(at(144)); }
    uint32_t isp_tsp() const { return load<uint32_t>(at(148)); }
    uint32_t tsp() const { return load<uint32_t>(at(152)); }
    uint32_t texture_control() const { return load<uint32_t>(at(156)); }
    void set_parameter_control(uint32_t v) const { store<uint32_t>(at(144), v); }
    void set_isp_tsp(uint32_t v) const { store<uint32_t>(at(148), v); }
    void set_tsp(uint32_t v) const { store<uint32_t>(at(152), v); }
    void set_texture_control(uint32_t v) const { store<uint32_t>(at(156), v); }
};

// The texture descriptor a context points to.
class TextureDescriptor : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t format() const { return load<uint32_t>(at(8)); }  // pixel format in bits 27..29
    uint32_t width() const { return load<uint32_t>(at(12)); }
    uint32_t height() const { return load<uint32_t>(at(16)); }
    uint32_t attributes() const { return load<uint32_t>(at(24)); }  // bit 0 mipmapped, 2 twiddled, 3 VQ, 4 stride
    uint32_t vram_address() const { return load<uint32_t>(at(28)); }
};

// Change mask bits.
constexpr uint32_t kDepthCompareChange = 1u << 0, kCullingChange = 1u << 1, kShadowChange = 1u << 4;
constexpr uint32_t kZWriteChange = 1u << 5, kSrcAlphaChange = 1u << 6, kDstAlphaChange = 1u << 7;
constexpr uint32_t kShadingChange = 1u << 3, kFogChange = 1u << 8, kOffsetChange = 1u << 9;
constexpr uint32_t kUseAlphaChange = 1u << 10, kIgnoreAlphaChange = 1u << 11, kClampChange = 1u << 12;
constexpr uint32_t kFlipChange = 1u << 13, kFilterChange = 1u << 14, kSuperSampleChange = 1u << 15;
constexpr uint32_t kMipmapAdjustChange = 1u << 16, kTextureShadingChange = 1u << 17, kColourClampChange = 1u << 18;
constexpr uint32_t kParameterKindChange = 1u << 20, kListTypeChange = 1u << 21, kColourTypeChange = 1u << 22;
constexpr uint32_t kUv16Change = 1u << 23, kSrcSelectChange = 1u << 24, kDstSelectChange = 1u << 25;
constexpr uint32_t kCacheBypassChange = 1u << 26, kStripLengthChange = 1u << 27, kUserClipChange = 1u << 28;

constexpr uint32_t kTypeMask = 0x1FFFFFFF;  // everything below the top three bits
constexpr uint32_t kSrcAlphaMask = 0xE3FFFFFF;  // clears the destination alpha bits 26..28
constexpr uint32_t kVolumeOptionBits = 0x60000000;
constexpr int32_t kTexturedShading = 1;  // shading >> 1
constexpr uint32_t kPalette4Bit = 0x28000000, kPalette8Bit = 0x30000000;
constexpr uint32_t kFormatBits = 0x38000000;

// The packer's frame: 36 bytes of locals below seven saved registers and pr. The filter lookup indexes the copy of
// kFilterCodes at +20 with the unchecked context field, so an index outside 0..3 reads the neighbouring frame
// words; the frame is laid out as the original's so that such a read finds the same words.
constexpr uint32_t kFrameBytes = 68;
constexpr uint32_t kFilterCopy = 20, kSavedPr = 36, kSavedR8 = 40;
constexpr uint32_t kSlotSrcKeep = 0, kSlotUvChange = 4, kSlotTextureControl = 8, kSlotOffsetChange = 12;

// TSP bits 29..31 (and for modes 0 and 1 also bits 26..28) for each source alpha mode; 7 and 9 change nothing.
uint32_t pack_src_alpha(uint32_t mode, uint32_t tsp) {
    const uint32_t keep = tsp & kTypeMask;
    switch (mode) {
        case 0: return ((keep | 0xA0000000) & kSrcAlphaMask) | 0x10000000;
        case 1: return ((keep | 0x80000000) & kSrcAlphaMask) | 0x14000000;
        case 2: return 0xC0000000 | keep;
        case 3: return 0x40000000 | keep;
        case 4: return 0xE0000000 | keep;
        case 5: return 0x60000000 | keep;
        case 6: return 0xA0000000 | keep;
        case 8: return 0x80000000 | keep;
        case 10: return 0x20000000 | keep;
        case 11: return keep;
        default: return tsp;
    }
}

// TSP bits 26..28 for each destination alpha mode (modes 0 and 1 set the source bits as well); 3 and 5 change
// nothing.
uint32_t pack_dst_alpha(uint32_t mode, uint32_t tsp) {
    const uint32_t keepSrc = tsp & kTypeMask;
    const uint32_t keep = tsp & kSrcAlphaMask;
    switch (mode) {
        case 0: return ((keepSrc | 0xA0000000) & kSrcAlphaMask) | 0x10000000;
        case 1: return ((keepSrc | 0x80000000) & kSrcAlphaMask) | 0x14000000;
        case 2: return 0x18000000 | keep;
        case 4: return 0x1C000000 | keep;
        case 6: return 0x14000000 | keep;
        case 7: return 0x0C000000 | keep;
        case 8: return 0x10000000 | keep;
        case 9: return 0x08000000 | keep;
        case 10: return 0x04000000 | keep;
        case 11: return keep;
        default: return tsp;
    }
}

uint32_t set_bit_if(uint32_t word, uint32_t bit, uint32_t condition) {
    return condition != 0 ? word | bit : word & ~bit;
}

}  // namespace

// pvr_pack_polygon_header: packs the changed render-state fields of `context` into its polygon header words; returns 0.
int32_t pack_polygon_header(uint32_t address) {
    const VertexContext context(address);
    uint32_t isp = context.isp_tsp();
    uint32_t tsp = context.tsp();
    uint32_t textureControl = context.texture_control();
    uint32_t parameterControl = context.parameter_control();

    GuestFrame frame(kFrameBytes);
    store<uint32_t>(frame[kSavedPr], g_cpu.pr);
    for (uint32_t r = 8; r <= 14; ++r) store<uint32_t>(frame[kSavedR8 + 4 * (r - 8)], g_cpu.r[r]);
    for (uint32_t i = 0; i < 4; ++i) store<uint32_t>(frame[kFilterCopy + 4 * i], load<uint32_t>(kFilterCodes + 4 * i));
    store<uint32_t>(frame[kSlotTextureControl], textureControl);

    // ISP/TSP instruction word.
    const uint32_t changes = context.changes();
    if (changes & kDepthCompareChange) isp = (isp & 0x1FFFFFFF) | (context.depth_compare() << 29);
    if (changes & kCullingChange) isp = (isp & 0xE7FFFFFF) | (context.culling() << 27);
    if (changes & kZWriteChange) isp = set_bit_if(isp, 0x04000000, context.z_write_disable());
    const uint32_t shadingChange = changes & kShadingChange;
    if (shadingChange) isp = (isp & 0xFDFFFFFF) | ((context.shading() >> 1) << 25);
    const uint32_t offsetChange = changes & kOffsetChange;
    store<uint32_t>(frame[kSlotOffsetChange], offsetChange);
    if (offsetChange) isp = (isp & 0xFEFFFFFF) | (context.offset_colour() << 24);
    if (shadingChange) isp = (isp & 0xFF7FFFFF) | ((context.shading() & 1) << 23);
    const uint32_t uvChange = changes & kUv16Change;
    store<uint32_t>(frame[kSlotUvChange], uvChange);
    if (uvChange) isp = (isp & 0xFFBFFFFF) | (context.uv_16bit() << 22);
    if (changes & kCacheBypassChange) isp = set_bit_if(isp, 0x00100000, context.cache_bypass());

    // TSP word.
    if (changes & kSrcAlphaChange) {
        const uint32_t mode = context.src_alpha_mode();
        if (mode < 12) tsp = pack_src_alpha(mode, tsp);
    }
    if (changes & kDstAlphaChange) {
        store<uint32_t>(frame[kSlotSrcKeep], tsp & kTypeMask);
        const uint32_t mode = context.dst_alpha_mode();
        if (mode < 12) tsp = pack_dst_alpha(mode, tsp);
    }
    if (changes & kSrcSelectChange) tsp = set_bit_if(tsp, 0x02000000, context.src_select());
    if (changes & kDstSelectChange) tsp = set_bit_if(tsp, 0x01000000, context.dst_select());
    if (changes & kFogChange) tsp = (tsp & 0xFF3FFFFF) | ((context.fog_mode() & 3) << 22);
    if (changes & kColourClampChange) tsp = set_bit_if(tsp, 0x00200000, context.colour_clamp());
    if (changes & kUseAlphaChange) tsp = set_bit_if(tsp, 0x00100000, context.use_alpha());
    if (changes & kIgnoreAlphaChange) tsp = set_bit_if(tsp, 0x00080000, context.ignore_texture_alpha());
    if (changes & kClampChange) tsp = (tsp & 0xFFFE7FFF) | (context.clamp_uv() << 15);
    if (changes & kFlipChange) tsp = (tsp & 0xFFF9FFFF) | (context.flip_uv() << 17);
    if (changes & kFilterChange) {
        const uint32_t code = load<uint32_t>(frame[kFilterCopy] + 4 * context.filter_mode());
        tsp = (tsp & 0xFFFF9FFF) | (code << 13);
    }
    if (changes & kSuperSampleChange) tsp = set_bit_if(tsp, 0x00001000, context.super_sample());
    if (changes & kMipmapAdjustChange) {
        uint32_t adjust = context.mipmap_d_adjust() & 0xF;
        if (adjust == 0) adjust = 4;  // 0 stands for the default adjustment, 1.0
        tsp = (tsp & 0xFFFFF0FF) | (adjust << 8);
    }
    if (changes & kTextureShadingChange) tsp = (tsp & 0xFFFFFF3F) | ((context.texture_shading() & 3) << 6);

    // Texture size codes in the TSP word, then the texture control word, for textured polygons.
    if (static_cast<int32_t>(context.shading()) >> 1 == kTexturedShading && context.texture() != 0) {
        tsp &= 0xFFFFFFC7;
        tsp |= call_game<uint32_t>(kConvertUvSize, TextureDescriptor(context.texture()).width()) << 3;
        tsp &= 0xFFFFFFF8;
        tsp |= call_game<uint32_t>(kConvertUvSize, TextureDescriptor(context.texture()).height());
    }
    if (static_cast<int32_t>(context.shading()) >> 1 == kTexturedShading && context.texture() != 0) {
        const TextureDescriptor texture(context.texture());
        const uint32_t attributes = texture.attributes();
        uint32_t word = textureControl & 0x7FFFFFFF;
        word |= (attributes & 1) << 31;  // mipmapped
        word &= 0xBFFFFFFF;
        word |= (attributes & 8) << 27;  // VQ compressed
        word &= 0xC7FFFFFF;
        word |= texture.format() & kFormatBits;
        const uint32_t format = word & kFormatBits;
        if (format == kPalette4Bit || format == kPalette8Bit) {
            word = (word & 0xF81FFFFF) | ((context.palette_bank() & 0x3F) << 21);
        } else {
            const uint32_t layout = TextureDescriptor(context.texture()).attributes();
            word &= 0xFBFFFFFF;
            word |= (~(layout & 4) & 4) << 24;  // scan order: set for non-twiddled textures
            word = (word & 0xFDFFFFFF) | ((layout & 16) << 21);  // stride select
        }
        word = (word & 0xFFE00000) | (TextureDescriptor(context.texture()).vram_address() >> 3);
        textureControl = word;
    }

    // Parameter control word.
    if (changes & kParameterKindChange) {
        const uint32_t kind = context.parameter_kind();
        if (kind == 0 || kind == 1) parameterControl = 0x80000000 | (parameterControl & kTypeMask);
        if (kind == 2) parameterControl = 0xA0000000 | (parameterControl & kTypeMask);
    }
    if (changes & kListTypeChange) parameterControl = (parameterControl & 0xF8FFFFFF) | (context.list_type() << 24);
    parameterControl |= 0x00800000;  // group enable
    const uint32_t stripLength =
        (changes & kStripLengthChange) ? context.strip_length() : load<uint32_t>(kDefaultStripLength);
    uint32_t header = (stripLength << 18) | (parameterControl & 0xFFF3FFFF);
    if (changes & kUserClipChange) header = (header & 0xFFFCFFFF) | (context.user_clip() << 16);
    header &= 0xFFFFFF3F;
    if ((context.options() & kVolumeOptionBits) != 0 && (context.list_type() & 1) != 0) header |= 0x40;
    if ((changes & kShadowChange) && (context.shadow() & 1) != 0) {
        header = (header & 0xFFFFFF7F) | (context.shadow() << 7);
        header = (header & 0xFFFFFFBF) | (load<uint32_t>(kModifierVolumeFlag) << 6);
    }
    if (changes & kColourTypeChange) header = (header & 0xFFFFFFCF) | (context.colour_type() << 4);
    if (shadingChange) {
        header = (header & 0xFFFFFFF7) | ((context.shading() >> 1) << 3);
        header = (header & 0xFFFFFFFD) | ((context.shading() & 1) << 1);
    }
    if (offsetChange) header = set_bit_if(header, 0x00000004, context.offset_colour());
    if (uvChange) header = context.uv_16bit() | (header & 0xFFFFFFFE);

    context.set_isp_tsp(isp & 0xFFD00000);
    context.set_tsp(tsp);
    context.set_texture_control(textureControl);
    context.set_parameter_control(header & 0xE78F00FF);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C04EA00, pvr_pack_polygon_header, game::gfx::pack_polygon_header)
