// File requests (0x54-byte records) used by the disc/file layer, and the
// small helpers around them.
#include <cstdint>

#include "abi.h"
#include "guest.h"

namespace vs2::game::engine {
namespace {

constexpr uint32_t kCd001Signature = 0x0C129A48;  // "CD001", the ISO-9660 volume descriptor id
constexpr int kCd001Length = 5;
constexpr uint32_t kDefaultHalfword = 0x0C129A44;  // halfword copied into new requests
constexpr uint32_t kSectorBytesMinusOne = 0x7FF;       // sector size is 2048
constexpr int kSectorShift = 11;
constexpr uint32_t kContextPointer = 0x0C18A4F8;  // global holding the address of the engine context

// A file request. Only the fields touched by these helpers are named; the
// meaning of the 32-bit fields at +4/+8/+12 is the caller's (buffer, offset,
// byte size in the order the setup functions take them).
class FileRequest : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    static constexpr uint32_t kSize = 0x54;

    uint32_t field_00() const { return load<uint32_t>(at(0)); }
    uint32_t field_04() const { return load<uint32_t>(at(4)); }
    uint32_t field_0c() const { return load<uint32_t>(at(12)); }
    int16_t in_use() const { return load<int16_t>(at(76)); }  // nonzero once set up
    int16_t status() const { return load<int16_t>(at(80)); }
    int16_t count() const { return load<int16_t>(at(82)); }

    void set_field_04(uint32_t v) const { store<uint32_t>(at(4), v); }
    void set_field_08(uint32_t v) const { store<uint32_t>(at(8), v); }
    void set_field_0c(uint32_t v) const { store<uint32_t>(at(12), v); }
    // Number of 2048-byte sectors needed for the byte size (arithmetic shift, as the original does).
    void set_sector_count(int32_t byte_size) const {
        const int32_t rounded = static_cast<int32_t>(static_cast<uint32_t>(byte_size) + kSectorBytesMinusOne);
        store<uint32_t>(at(16), static_cast<uint32_t>(rounded >> kSectorShift));
    }
    void clear_word(uint32_t offset) const { store<uint32_t>(at(offset), 0); }
    void clear_half(uint32_t offset) const { store<uint16_t>(at(offset), 0); }
    void set_in_use(int16_t v) const { store<uint16_t>(at(76), static_cast<uint16_t>(v)); }
    void set_half_78(uint16_t v) const { store<uint16_t>(at(78), v); }
};

}  // namespace

// Compares five bytes at arg+1 with "CD001". Returns 1 when they match.
int check_cd001_signature(uint32_t descriptor) {
    uint32_t actual = descriptor + 1;
    uint32_t expected = kCd001Signature;
    for (int i = 0; i < kCd001Length; ++i) {
        const int8_t a = load<int8_t>(actual++);
        const int8_t b = load<int8_t>(expected++);
        if (a != b) return 0;
    }
    return 1;
}

// Stores `value` at +0x30 of the engine context (the address in the global
// kContextPointer). Always returns 1.
int set_context_word_30(uint32_t value) {
    const uint32_t context = load<uint32_t>(kContextPointer);
    store<uint32_t>(context + 48, value);
    return 1;
}

// Initialises a request unless it is already in use (then returns 0).
// `byte_size` also determines the sector count. Returns the request.
uint32_t file_req_init(uint32_t request, uint32_t buffer, uint32_t second, int32_t byte_size) {
    const FileRequest r(request);
    if (r.in_use() != 0) return 0;
    r.set_field_04(buffer);
    r.set_field_08(second);
    r.set_field_0c(static_cast<uint32_t>(byte_size));
    r.set_sector_count(byte_size);
    for (uint32_t offset : {20u, 24u, 28u, 32u, 36u, 44u, 52u, 60u, 64u, 68u}) r.clear_word(offset);
    r.clear_half(72);
    r.clear_half(74);
    r.set_in_use(1);
    r.set_half_78(load<uint16_t>(kDefaultHalfword));
    r.clear_half(80);
    r.clear_half(82);
    return request;
}

// Re-arms an existing request with new fields. Returns 0 when the request is
// null or its first word points to a record whose +0x1C link is the request
// itself (busy); otherwise returns the request.
uint32_t file_req_setup(uint32_t request, uint32_t buffer, uint32_t second, int32_t byte_size) {
    if (request == 0) return 0;
    const FileRequest r(request);
    const uint32_t owner = r.field_00();
    if (load<uint32_t>(owner + 28) == request) return 0;
    r.set_field_04(buffer);
    r.set_field_08(second);
    r.set_field_0c(static_cast<uint32_t>(byte_size));
    r.set_sector_count(byte_size);
    for (uint32_t offset : {20u, 24u, 28u, 32u, 60u, 68u}) r.clear_word(offset);
    r.clear_half(72);
    r.clear_half(74);
    r.set_in_use(1);
    r.clear_half(80);
    r.clear_half(82);
    return request;
}

// Clears a three-word list node and stores `value` in its middle word.
uint32_t file_node_init(uint32_t node, uint32_t value) {
    store<uint32_t>(node, 0);
    store<uint32_t>(node + 4, value);
    store<uint32_t>(node + 8, 0);
    return node;
}

// If the request is in use, stores its +0x0C word at *out and returns 1.
int file_get_buf(uint32_t request, uint32_t out) {
    if (request == 0) return 0;
    const FileRequest r(request);
    if (r.in_use() == 0) return 0;
    const uint32_t value = r.field_0c();
    store<uint32_t>(out, value);
    return 1;
}

constexpr int kStatusInvalid = -10;

// Request status halfword; -10 for a null or unused request.
int file_get_status(uint32_t request) {
    if (request == 0) return kStatusInvalid;
    const FileRequest r(request);
    if (r.in_use() == 0) return kStatusInvalid;
    return r.status();
}

// Request count halfword; 0 for a null or unused request.
int file_get_count(uint32_t request) {
    if (request == 0) return 0;
    const FileRequest r(request);
    if (r.in_use() == 0) return 0;
    return r.count();
}

}  // namespace vs2::game::engine

VS2_GAME_FUNCTION(0x0C02013A, gd_check_cd001_sig, game::engine::check_cd001_signature)
VS2_GAME_FUNCTION(0x0C02015C, engine_set_context_word_30, game::engine::set_context_word_30)
VS2_GAME_FUNCTION(0x0C020BBE, file_req_init, game::engine::file_req_init)
VS2_GAME_FUNCTION(0x0C0214DE, file_req_setup, game::engine::file_req_setup)
VS2_GAME_FUNCTION(0x0C02152C, engine_file_node_init, game::engine::file_node_init)
VS2_GAME_FUNCTION(0x0C021588, file_get_buf, game::engine::file_get_buf)
VS2_GAME_FUNCTION(0x0C021B00, file_get_status, game::engine::file_get_status)
VS2_GAME_FUNCTION(0x0C021C5C, file_get_count, game::engine::file_get_count)
