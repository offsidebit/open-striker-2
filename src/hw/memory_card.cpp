// The memory card (memory_card.h).
#include "memory_card.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "dc.h"

namespace vs2 {

// Card autopilot (native save UX): from the boot-time card scan until the game loads or creates its save, answer the
// memory-card screens automatically.
static uint64_t g_cardScanFrame = 0;
static bool g_cardDone = std::getenv("VS2_CARD_UI") != nullptr;
static uint64_t g_cardDoneFrame = 0;     // phase 2: dismiss the confirmation message
bool g_cardFinished = std::getenv("VS2_CARD_UI") != nullptr;

void card_note_disc_read() {             // the next scene is loading: hand control back
    if (g_cardDone && !g_cardFinished && g_cardDoneFrame && g_frames > g_cardDoneFrame + 30) g_cardFinished = true;
}

// Buttons the card autopilot presses this frame (A, then Left: grid -> dialog -> YES -> confirm).
uint32_t card_autopilot_buttons() {
    if (g_cardDone) {
        if (g_cardFinished || g_frames > g_cardDoneFrame + 1200) {
            g_cardFinished = true;
            return 0;
        }
        return ((g_frames - g_cardDoneFrame) % 40) >= 30 && ((g_frames - g_cardDoneFrame) % 40) < 34 ? 1u << 2 : 0;
    }
    if (!g_cardScanFrame || g_frames < g_cardScanFrame + 60) return 0;
    if (g_frames > g_cardScanFrame + 6000) {
        g_cardDone = true;
        return 0;
    }
    const uint64_t ph = (g_frames - g_cardScanFrame) % 40;
    if (ph < 4) return 1u << 2;          // A
    if (ph >= 20 && ph < 24) return 1u << 6;   // Left
    return 0;
}

static uint8_t g_vmu[kCardBlocks * kCardBlockBytes];
static bool g_vmuLoaded = false, g_vmuDirty = false;
std::string g_vmuPath;

static void vmu_format() {
    std::memset(g_vmu, 0, sizeof g_vmu);
    uint8_t* root = g_vmu + 255 * 512;
    std::memset(root, 0x55, 16);
    root[0x10] = 1;
    root[0x11] = 0xFF;
    root[0x12] = 0xFF;
    root[0x13] = 0xFF;
    root[0x14] = 0x64;
    const uint8_t ts[8] = {0x20, 0x26, 0x11, 0x18, 0x12, 0x00, 0x00, 0x03};
    std::memcpy(root + 0x30, ts, 8);
    auto w16 = [&](uint8_t* p, uint16_t v) {
        p[0] = v & 0xFF;
        p[1] = v >> 8;
    };
    // 0x40..0x57 is what GET MEDIA INFO returns (layout of a factory-formatted card).
    const uint8_t mi[24] = {0xff, 0, 0, 0, 0xff, 0, 0xfe, 0, 1, 0, 0xfd, 0,
                            0x0d, 0, 0, 0, 0xc8, 0, 0x1f, 0, 0, 0, 0x80, 0};
    std::memcpy(root + 0x40, mi, 24);
    uint8_t* fat = g_vmu + 254 * 512;
    for (int b = 0; b < 256; ++b) w16(fat + b * 2, 0xFFFC);     // free
    w16(fat + 255 * 2, 0xFFFA);
    w16(fat + 254 * 2, 0xFFFA);
    for (int b = 253; b > 241; --b) w16(fat + b * 2, (uint16_t)(b - 1));
    w16(fat + 241 * 2, 0xFFFA);
}
static void vmu_load() {
    if (g_vmuLoaded) return;
    g_vmuLoaded = true;
    if (FILE* f = g_vmuPath.empty() ? nullptr : std::fopen(g_vmuPath.c_str(), "rb")) {
        size_t n = std::fread(g_vmu, 1, sizeof g_vmu, f);
        std::fclose(f);
        if (n == sizeof g_vmu) return;
    }
    vmu_format();
    g_vmuDirty = true;
}
void vmu_flush() {
    if (!g_vmuDirty || g_vmuPath.empty()) return;
    if (FILE* f = std::fopen(g_vmuPath.c_str(), "wb")) {
        std::fwrite(g_vmu, 1, sizeof g_vmu, f);
        std::fclose(f);
        g_vmuDirty = false;
    }
}

// The autopilot's milestones: the scan reads the system area (from block 241 on), the first access to a file block
// after it is the save being loaded or created.
static void note_access(uint32_t block, bool write) {
    constexpr uint32_t kSystemArea = 241;
    if (g_cardDone) return;
    if (!write && block >= kSystemArea && !g_cardScanFrame) g_cardScanFrame = g_frames;
    if (write || block < kSystemArea) {
        g_cardDone = true;
        g_cardDoneFrame = g_frames;
        LOGI("[card] save %s on VMU A1 (%s)", write ? "created" : "loaded", g_vmuPath.c_str());
    }
}

void card_media_info(uint8_t* out) {
    vmu_load();
    std::memcpy(out, g_vmu + 255 * kCardBlockBytes + 0x40, kCardMediaInfoBytes);
}

bool card_read_block(uint32_t block, uint8_t* out) {
    vmu_load();
    note_access(block, false);
    if (block >= kCardBlocks) return false;
    std::memcpy(out, g_vmu + block * kCardBlockBytes, kCardBlockBytes);
    return true;
}

void card_write(uint32_t block, uint32_t phase, const uint8_t* data, uint32_t bytes) {
    vmu_load();
    note_access(block, true);
    if (block >= kCardBlocks) return;
    const uint32_t offset = phase * kCardPhaseBytes;
    if (offset < kCardBlockBytes)
        std::memcpy(g_vmu + block * kCardBlockBytes + offset, data, std::min(bytes, kCardBlockBytes - offset));
    g_vmuDirty = true;
}

}  // namespace vs2
