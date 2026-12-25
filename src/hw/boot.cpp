// Boot: read the boot block and the program image from the disc into RAM, set up the HLE BIOS.
#include <zlib.h>
#include <cstring>
#include <string>
#include <vector>
#include "dc.h"

namespace vs2 {

void mem_init();
bool g_widescreen = false;
float g_wideVisW = 640.0f;   // visible width in game-screen units (853.3 for 16:9)

namespace {

constexpr uint32_t kSectorBytes = 2048;
constexpr uint32_t kDataSession = 45000;       // first sector of the disc's data session: the boot block
constexpr uint32_t kBootBlockSectors = 16;
constexpr uint32_t kVolumeDescriptor = kDataSession + 16;
constexpr char kProgramName[] = "1ST_READ.BIN";

// The code in src/game reads the program's tables and variables at fixed addresses, so only this release works
// (Virtua Striker 2, USA).
constexpr uint32_t kProgramBytes = 2162688;
constexpr uint32_t kProgramCrc = 0x76B92CE7, kBootBlockCrc = 0xB50336A8;

uint32_t word_at(const uint8_t* bytes) {
    uint32_t value;
    std::memcpy(&value, bytes, sizeof value);
    return value;
}

uint32_t checksum(const std::vector<uint8_t>& bytes, uint32_t count) { return static_cast<uint32_t>(crc32(0, bytes.data(), count)); }

// The program's first sector and size, from the root directory (ISO 9660); false when the disc has no such file.
bool find_program(uint32_t& sector, uint32_t& size) {
    std::vector<uint8_t> volume(kSectorBytes);
    if (!disc_read(kVolumeDescriptor, 1, volume.data()) || std::memcmp(&volume[1], "CD001", 5) != 0) return false;
    const uint32_t rootSector = word_at(&volume[158]), rootBytes = word_at(&volume[166]);
    if (rootBytes == 0 || rootBytes > 1u << 20) return false;
    std::vector<uint8_t> records((rootBytes + kSectorBytes - 1) / kSectorBytes * kSectorBytes);
    if (!disc_read(rootSector, static_cast<uint32_t>(records.size() / kSectorBytes), records.data())) return false;
    constexpr size_t kNameLength = sizeof kProgramName - 1;
    for (size_t at = 0; at + 33 + kNameLength <= records.size();) {
        const uint32_t length = records[at];
        if (length == 0) {   // records do not cross sectors
            at = (at / kSectorBytes + 1) * kSectorBytes;
            continue;
        }
        const uint32_t nameLength = records[at + 32];
        if (nameLength >= kNameLength && std::memcmp(&records[at + 33], kProgramName, kNameLength) == 0 &&
            (nameLength == kNameLength || records[at + 33 + kNameLength] == ';')) {
            sector = word_at(&records[at + 2]);
            size = word_at(&records[at + 10]);
            return true;
        }
        at += length;
    }
    return false;
}

}  // namespace

bool boot_from_disc(const std::string& discPath, uint32_t* entry) {
    mem_init();
    if (!disc_open(discPath)) {
        std::fprintf(stderr, "cannot read %s as a disc image (.cdi)\n", discPath.c_str());
        return false;
    }
    std::vector<uint8_t> bootBlock(kBootBlockSectors * kSectorBytes);
    std::vector<uint8_t> program((kProgramBytes + kSectorBytes - 1) / kSectorBytes * kSectorBytes);
    uint32_t sector = 0, size = 0;
    if (!find_program(sector, size) || size != kProgramBytes || !disc_read(kDataSession, kBootBlockSectors, bootBlock.data()) ||
        !disc_read(sector, static_cast<uint32_t>(program.size() / kSectorBytes), program.data()) ||
        checksum(program, kProgramBytes) != kProgramCrc ||
        checksum(bootBlock, static_cast<uint32_t>(bootBlock.size())) != kBootBlockCrc) {
        std::fprintf(stderr, "%s is not the supported release: Virtua Striker 2 for the Dreamcast, USA\n", discPath.c_str());
        return false;
    }
    std::memcpy(g_ram + 0x8000, bootBlock.data(), bootBlock.size());
    std::memcpy(g_ram + 0x10000, program.data(), kProgramBytes);
    LOGI("boot: program image (%u bytes) at 8c010000, from %s", kProgramBytes, discPath.c_str());
    bios_install(&g_cpu);
    // The first 64 KB of 1ST_READ.BIN is Katana's system startup: it installs the
    // exception/interrupt handlers in the system area (VBR 0x8C00F400) and then
    // enters the game proper at 0x0C020000. It runs on top of the HLE BIOS.
    *entry = 0xAC010000;
    g_cpu.pc = *entry;
    return true;
}

}  // namespace vs2
