// The sound command log's debug screen: while the debug switch is on, the last 32 records of the log ring
// (command_ring.cpp) are printed as a table, coloured by the kind of argument, with the sound's name, the pack
// load / release note or the name of the driver command after each row.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::sound {
namespace {

constexpr uint32_t kDebugSwitch = 0x0C1AA884;        // word: non-zero shows the screen

constexpr uint32_t kSetTextScale = 0x0C027E40;       // gfx_set_pair(a, b)
constexpr uint32_t kDebugTextPosition = 0x0C027FB0;  // debug text cursor (column, row)
constexpr uint32_t kDebugTextColour = 0x0C028040;    // debug text colour (ARGB)
constexpr uint32_t kDebugPrint = 0x0C028050;         // printf-style; every argument on the stack
constexpr uint32_t kTextScale = 12;
constexpr uint32_t kColumn = 1, kHeaderRow = 3, kFirstRow = 4;

// Strings.
constexpr uint32_t kHeader = 0x0C18A20C;        // "REQ  CODE   VAL  PORT TIME ERR  NAME"
constexpr uint32_t kRowFormat = 0x0C18A234;     // "%04X %06X %04X %04X %04X %04X "
constexpr uint32_t kNameFormat = 0x0C18A254;    // "%s"
constexpr uint32_t kPackLoad = 0x0C18A258;      // "PACK LOAD"
constexpr uint32_t kPackFree = 0x0C18A264;      // "PACK FREE"
constexpr uint32_t kCommandNames = 0x0C1246E0;  // word per driver command 0..19: its name ("ALL OFF", "BGM VOL", ...)
constexpr uint32_t kCommandNameCount = 20;

// Log ring.
constexpr uint32_t kRing = 0x0C362548;
constexpr uint32_t kRingWriteIndex = 0x0C364548;  // word: next record to write
constexpr uint32_t kRingIndexMask = 511;
constexpr uint32_t kRecordSize = 16;
constexpr uint32_t kShownRecords = 32;
constexpr uint32_t kSoundCount = 0x0C3624F0;  // word: commands below it are sound ids
constexpr uint32_t kSoundNamesPointer = 0x0C3624E8;  // word: address of a name pointer per sound id

// Log record fields.
constexpr uint32_t kCommand = 0, kArgument = 4, kParamA = 8, kParamB = 10, kParamC = 12, kFrame = 14;
constexpr uint32_t kArgumentMask = 0x00FFFFFF;
constexpr uint32_t kArgumentKindBits = 0xA9;
constexpr uint32_t kKindA8 = 0xA8, kKindA9 = 0xA9;
constexpr int32_t kLogLoad = 0x7F000000;  // from here up: pack load / release records (argument 1 or 2)
constexpr int32_t kFirstDriverCommand = 0x70000000;
constexpr uint32_t kDriverCommandBits = 0x7F;
constexpr uint32_t kLoaded = 1, kReleased = 2;

// Colours.
constexpr uint32_t kGrey = 0xFFBFBFBF;  // not a sound id
constexpr uint32_t kYellow = 0xFFBFBF00;  // sound with an 0xA8 argument
constexpr uint32_t kGreen = 0xFF00BF00;  // sound with an 0xA9 argument
constexpr uint32_t kRed = 0xFFBF0000;  // any other sound, and records with an error (parameter B)
constexpr uint32_t kDefaultColour = 0xFFFFFFFF;

void set_colour(uint32_t colour) { call_game(kDebugTextColour, colour); }

void print(uint32_t text) {
    PushedWords pushed{text};
    call_game(kDebugPrint);
}

// The text after a record's numbers.
void print_note(uint32_t record) {
    const int32_t command = load<int32_t>(record + kCommand);
    if (command < load<int32_t>(kSoundCount)) {
        const uint32_t names = load<uint32_t>(kSoundNamesPointer);
        if (names == 0) return;
        const uint32_t name = load<uint32_t>(names + 4 * load<uint32_t>(record + kCommand));
        PushedWords pushed{name, kNameFormat};
        call_game(kDebugPrint);
        return;
    }
    if (load<int32_t>(record + kCommand) >= kLogLoad) {
        const uint32_t argument = load<uint32_t>(record + kArgument);
        if (argument == kLoaded)
            print(kPackLoad);
        else if (argument == kReleased)
            print(kPackFree);
        return;
    }
    if (load<int32_t>(record + kCommand) < kFirstDriverCommand) return;
    const uint32_t driverCommand = load<uint32_t>(record + kCommand) & kDriverCommandBits;
    if (driverCommand >= kCommandNameCount) return;
    print(load<uint32_t>(kCommandNames + 4 * driverCommand));
}

}  // namespace

// snd_log_ring_dump @0C1243F4
void log_ring_dump() {
    if (load<uint32_t>(kDebugSwitch) == 0) return;
    GuestFrame frame(32);  // seven registers and pr
    call_game(kSetTextScale, kTextScale, kTextScale);
    call_game(kDebugTextPosition, kColumn, kHeaderRow);
    print(kHeader);
    for (uint32_t row = 0; row < kShownRecords; ++row) {
        const uint32_t index = (load<uint32_t>(kRingWriteIndex) + row - kShownRecords) & kRingIndexMask;
        call_game(kDebugTextPosition, kColumn, kFirstRow + row);
        const uint32_t record = kRing + kRecordSize * index;
        if (load<int32_t>(record + kCommand) >= load<int32_t>(kSoundCount)) {
            set_colour(kGrey);
        } else {
            const uint32_t kind = load<uint32_t>(record + kArgument) & kArgumentKindBits;
            set_colour(kind == kKindA8 ? kYellow : kind == kKindA9 ? kGreen : kRed);
        }
        if (load<int16_t>(record + kParamB) != 0) set_colour(kRed);
        {
            PushedWords pushed{load<uint16_t>(record + kParamB),
                               load<uint16_t>(record + kFrame),
                               load<uint16_t>(record + kParamC),
                               load<uint16_t>(record + kParamA),
                               load<uint32_t>(record + kArgument) & kArgumentMask,
                               static_cast<uint16_t>(load<uint32_t>(record + kCommand)),
                               kRowFormat};
            call_game(kDebugPrint);
        }
        print_note(record);
    }
    set_colour(kDefaultColour);
}

}  // namespace vs2::game::sound

VS2_GAME_FUNCTION(0x0C1243F4, snd_log_ring_dump, game::sound::log_ring_dump)
