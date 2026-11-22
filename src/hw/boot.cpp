// Boot: copy the built-in boot block and program image to RAM, set up the HLE BIOS.
#include <cstring>
#include <string>
#include <vector>
#include "dc.h"

namespace vs2 {

void mem_init();
void widescreen_boot_patch();
bool g_widescreen = false;
float g_wideVisW = 640.0f;   // visible width in game-screen units (853.3 for 16:9)

// Embedded by tools/embed_image.py (gen/image): the 16-sector boot
// block and the program image. The disc is opened for the game's assets only.
extern "C" const uint8_t vs2_ip_bin[], vs2_program_image[];
extern "C" const uint32_t vs2_ip_bin_size, vs2_program_image_size;

bool boot_from_disc(const std::string& discPath, uint32_t* entry) {
    mem_init();
    if (!disc_open(discPath)) {
        std::fprintf(stderr, "cannot open disc image %s\n", discPath.c_str());
        return false;
    }
    std::memcpy(g_ram + 0x8000, vs2_ip_bin, vs2_ip_bin_size);
    std::memcpy(g_ram + 0x10000, vs2_program_image, vs2_program_image_size);
    LOGI("boot: program image (%u bytes, built in) at 8c010000; assets from %s", vs2_program_image_size,
         discPath.c_str());
    bios_install(&g_cpu);
    widescreen_boot_patch();   // src/port/widescreen_boot.cpp (no-op unless --widescreen)
    // The first 64 KB of 1ST_READ.BIN is Katana's system startup: it installs the
    // exception/interrupt handlers in the system area (VBR 0x8C00F400) and then
    // enters the game proper at 0x0C020000. It runs on top of the HLE BIOS.
    *entry = 0xAC010000;
    g_cpu.pc = *entry;
    return true;
}

}  // namespace vs2
