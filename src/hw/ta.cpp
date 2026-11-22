// Tile Accelerator FIFO: tracks parameter sizes (so list-end interrupts fire at
// the right place) and records each frame's display list for the renderer.
#include <map>
#include "dc.h"
#include "registers.h"
#include "ta.h"

namespace vs2 {

static std::map<uint32_t, TaContext> g_ctx;
static TaContext* g_cur = nullptr;
static int listType = -1;
static int vertBytes = 32;
static bool need2nd = false;

static uint32_t key_of(uint32_t base) { return base & 0xF00000; }

void ta_list_init(uint32_t ispBase, uint32_t) {
    TaContext& c = g_ctx[key_of(ispBase)];
    c.key = key_of(ispBase);
    c.data.clear();
    g_cur = &c;
    listType = -1;
    need2nd = false;
}
void ta_list_cont() {
    listType = -1;
    need2nd = false;
}
uint32_t ta_next_opb() { return pvr_reg(reg::kPvrTaNextOpbInit); }

TaContext* ta_find_context(uint32_t paramBase) {
    auto it = g_ctx.find(key_of(paramBase));
    return it == g_ctx.end() ? nullptr : &it->second;
}

static int vertex_size_for(uint32_t pcw) {
    const bool tex = pcw & 8, uv16 = pcw & 1, vol = pcw & 0x40;
    const int col = (pcw >> 4) & 3;
    if (!vol) {
        if (!tex) return 32;
        if (col == 1) return 64;
        return 32;
    }
    if (!tex) return 32;
    (void)uv16;
    return 64;
}
static bool header_is_64(uint32_t pcw) {
    const bool vol = pcw & 0x40, offset = pcw & 4;
    const int col = (pcw >> 4) & 3;
    if (!vol) return col == 2 && offset;
    return col == 2;
}

void ta_write_block(const uint8_t* p) {
    if (!g_cur) ta_list_init(pvr_reg(reg::kPvrTaIspBase), 0);
    g_cur->data.insert(g_cur->data.end(), p, p + 32);
    if (need2nd) {
        need2nd = false;
        return;
    }
    uint32_t pcw;
    std::memcpy(&pcw, p, 4);
    switch (pcw >> 29) {
        case 0:                                   // end of list
            if (listType >= 0) {
                static const int bit[8] = {7, 8, 9, 10, 21, 21, 21, 21};
                holly_raise_nrm(bit[listType & 7]);
            }
            listType = -1;
            break;
        case 1:
        case 2: break;                    // user tile clip / object list set
        case 4:                                   // polygon or modifier-volume header
            if (listType < 0) listType = (pcw >> 24) & 7;
            if (listType == 1 || listType == 3) {
                vertBytes = 64;
            } else {
                vertBytes = vertex_size_for(pcw);
                if (header_is_64(pcw)) need2nd = true;
            }
            break;
        case 5:                                   // sprite header
            if (listType < 0) listType = (pcw >> 24) & 7;
            vertBytes = 64;
            break;
        case 7:                                   // vertex
            if (vertBytes == 64) need2nd = true;
            break;
        default: note_unhandled("ta", pcw >> 29, pcw, 4, true);
    }
}

void ta_texture_write(uint32_t addr, const uint8_t* p, uint32_t len) {
    const bool path32 = (addr & 0x02000000) ? holly_sb(reg::kSbLmmode1) & 1 : holly_sb(reg::kSbLmmode0) & 1;
    for (uint32_t i = 0; i < len; ++i) {
        uint32_t off = (addr + i) & 0x7FFFFF;
        const uint32_t o = path32 ? vram32_to_64(off) : off;
        if ((i & 63) == 0 || ((o & 4095) == 0)) {
            ++g_vramPageGen[o >> 12];
            ++g_texEpoch;
        }
        g_vram[o] = p[i];
    }
}

}  // namespace vs2
