// DTPK sound bank (AM2 AICA format) - native side.
//
// A DTPK file is the sound bank AM2 games feed to the AICA: a set of tables
// (combination, program, sequencer, effects) plus a sample table pointing at
// either 4-bit AICA/Yamaha ADPCM or 8/16-bit PCM data.
// Layout per the AM2 DTPK SND specification.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

namespace vs2 {

struct DtpkSample {
    std::uint32_t offset = 0;    // absolute offset of sample data in the file
    std::uint32_t length = 0;    // bytes
    std::uint16_t loopStart = 0; // in samples
    std::uint16_t loopEnd = 0;
    bool adpcm = false;          // 4-bit AICA ADPCM
    bool eightBit = false;       // else 16-bit PCM
    bool stereo = false;
};

struct DtpkBank {
    std::uint32_t declaredSize = 0;
    std::uint32_t tables[8] = {0};   // combination, program, unknown, sequencer,
                                     // spi, ics, effects, sample
    std::vector<DtpkSample> samples;
};

// Decodes one sample to mono int16 PCM using the bank's file bytes.
std::vector<std::int16_t> decodeSample(const std::vector<std::uint8_t>& fileData,
                                       const DtpkSample& s);

std::optional<DtpkBank> loadDtpk(const std::vector<std::uint8_t>& data);

// AICA / Yamaha 4-bit ADPCM decoder (2 samples per byte, low nibble first).
void decodeAicaAdpcm(const std::uint8_t* src, std::size_t n, std::vector<std::int16_t>& out);

}  // namespace vs2
