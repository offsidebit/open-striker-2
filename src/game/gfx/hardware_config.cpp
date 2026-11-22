// Texture-memory configuration at start-up: picks the texture memory size from the hardware option, programs the
// PVR register that tells it, and claims the free-list block records that describe the texture banks.
#include "abi.h"
#include "guest.h"

namespace vs2::game::gfx {
namespace {

constexpr uint32_t kGetHardwareOption = 0x0C057520;   // kamui_config_lookup(name, fallback, value) -> option
constexpr uint32_t kPvrWriteRegister = 0x0C058AC4;    // pvr_write_reg(register offset, value)
constexpr uint32_t kTexBanksReset = 0x0C054B20;       // tex_banks_reset()
constexpr uint32_t kClaimBlock = 0x0C056560;          // tex_claim_free_slot() -> block record or 0

constexpr uint32_t kOptionName = 0x0C12B608, kOptionFallback = 0x0C12B614;
constexpr uint32_t kMemoryMode = 0x0C18AE04;          // 1 selects the layout of the first bank
constexpr uint32_t kTextureMemory = 0x0C23A670;       // texture memory size
constexpr uint32_t kBankSize = 0x0C18AE08;            // size words of the bank layout, see below
constexpr uint32_t kBankBase = 0x0C18AE0C;
constexpr uint32_t kBankSecondSize = 0x0C18AE10;
constexpr uint32_t kBankSecondBase = 0x0C18AE14;
constexpr uint32_t kBankThirdBase = 0x0C18AE18;
constexpr uint32_t kBankLists = 0x0C18AE1C;           // two free lists of 20 bytes: head word at +8, tail at +12
constexpr uint32_t kListBytes = 20;
constexpr uint32_t kListsSizeWord = 16, kListsBaseWord = 36;

constexpr uint32_t kSize16Mb = 0x01000000, kSize8Mb = 0x00800000, kSize4Mb = 0x00400000;
constexpr uint32_t kMemoryRegister = 228;             // PVR register told about the layout
constexpr int32_t kLayoutFailed = 3;

class BlockRecord : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t previous() const { return load<uint32_t>(at(4)); }
    void set_previous(uint32_t value) const { store<uint32_t>(at(4), value); }
    uint32_t next() const { return load<uint32_t>(at(8)); }
    void set_next(uint32_t value) const { store<uint32_t>(at(8), value); }
    void set_base(uint32_t value) const { store<uint32_t>(at(12), value); }
    void set_size(uint32_t value) const { store<uint32_t>(at(16), value); }
};

// Pushes `block` on the front of the list at `list` (head word at +8, tail word at +12).
void list_push_front(uint32_t list, const BlockRecord& block) {
    block.set_next(load<uint32_t>(list + 8));
    store<uint32_t>(list + 8, block.address());
    block.set_previous(load<uint32_t>(list + 12));
    store<uint32_t>(list + 12, block.address());
}

}  // namespace

// Chooses the texture memory layout from the hardware option (16 MB when set) and the memory mode, records the bank
// sizes, tells the PVR, and builds the free-list records for the banks. In memory mode 1 a single block record is
// claimed; otherwise two. Returns 0, or 3 when a record could not be claimed.
int32_t gfx_init_hardware_config() {
    constexpr uint32_t kFrameBytes = 32;   // pr and r8-r14
    GuestFrame frame(kFrameBytes);

    const bool single_bank = load<uint32_t>(kMemoryMode) == 1;
    const uint32_t option = call_game<uint32_t>(kGetHardwareOption, kOptionName, kOptionFallback, 0u);
    const bool large = option == 1;

    if (single_bank) {
        // The first bank covers everything: 16 MB when the option asks for it, else 8 MB.
        const uint32_t size = large ? kSize16Mb : kSize8Mb;
        store<uint32_t>(kTextureMemory, size);
        store<uint32_t>(kBankSize, size);
        store<uint32_t>(kBankBase, 0);
        store<uint32_t>(kBankSecondSize, size);
        store<uint32_t>(kBankSecondBase, size);
        store<uint32_t>(kBankThirdBase, 0);
    } else if (large) {
        store<uint32_t>(kTextureMemory, kSize16Mb);
        store<uint32_t>(kBankSize, kSize8Mb);
        store<uint32_t>(kBankBase, 0);
        store<uint32_t>(kBankSecondSize, kSize8Mb);
        store<uint32_t>(kBankSecondBase, kSize8Mb);
        store<uint32_t>(kBankThirdBase, kSize8Mb);
    } else {
        store<uint32_t>(kTextureMemory, kSize8Mb);
        store<uint32_t>(kBankSize, kSize4Mb);
        store<uint32_t>(kBankBase, 0);
        store<uint32_t>(kBankSecondSize, kSize4Mb);
        store<uint32_t>(kBankSecondBase, kSize4Mb);
        store<uint32_t>(kBankThirdBase, kSize4Mb);
    }
    call_game(kPvrWriteRegister, kMemoryRegister, 0u);
    call_game(kTexBanksReset);

    store<uint32_t>(kBankLists + kListsSizeWord, load<uint32_t>(kBankSecondSize));
    store<uint32_t>(kBankLists + kListsBaseWord, load<uint32_t>(kBankThirdBase));

    const BlockRecord first(call_game<uint32_t>(kClaimBlock));
    if (!first) return kLayoutFailed;
    first.set_base(load<uint32_t>(kBankBase));
    first.set_size(load<uint32_t>(kBankSecondSize));
    list_push_front(kBankLists, first);
    if (single_bank) return 0;

    // Two-bank layouts claim a second record for the upper bank.
    const BlockRecord second(call_game<uint32_t>(kClaimBlock));
    if (!second) return kLayoutFailed;
    second.set_base(load<uint32_t>(kBankSecondBase));
    second.set_size(load<uint32_t>(kBankThirdBase));
    list_push_front(kBankLists + kListBytes, second);
    return 0;
}

}  // namespace vs2::game::gfx

VS2_GAME_FUNCTION(0x0C054BE0, gfx_init_hardware_config, game::gfx::gfx_init_hardware_config)
