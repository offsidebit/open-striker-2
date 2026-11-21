// Stadium objects drawn in groups of three: each object record (44 bytes, consecutive, the first one listed in the
// pointer table 0C2E42A8) gives a position (+16, +20, +24) and a heading (u16 +10); the group's model ids are three
// s16 entries of a per-kind table.
//
// The current matrix is replaced for every object - it is not saved: a matrix with the object's translation and
// heading is built in XMTRX and the model drawer composes it with the camera.
#include "abi.h"
#include "math/current_matrix.h"

namespace vs2::game::stadium {
namespace {

constexpr uint32_t kObjectTable = 0x0C2E42A8;    // pointers to the first record of each group
constexpr uint32_t kRecordSize = 44;
constexpr uint32_t kRecordHeading = 10, kRecordPosition = 16;
constexpr uint32_t kDrawModel = 0x0C1145A6;      // model_draw_index_unit(id)
constexpr int kObjectsPerGroup = 3;

// The group of `section`: its index is 3 * section in the low byte, for the records and for the model table.
uint32_t group_index(uint32_t section) { return (section * 3) & 0xFF; }

// The rotation part becomes the identity and the translation the object's position; the bottom row (elements 3, 7,
// 11, 15) keeps what the current matrix had.
void place_at(uint32_t record) {
    float* m = math::current_matrix();
    m[0] = 1.0f, m[1] = 0.0f, m[2] = 0.0f;
    m[4] = 0.0f, m[5] = 1.0f, m[6] = 0.0f;
    m[8] = 0.0f, m[9] = 0.0f, m[10] = 1.0f;
    m[12] = load<float>(record + kRecordPosition);
    m[13] = load<float>(record + kRecordPosition + 4);
    m[14] = load<float>(record + kRecordPosition + 8);
}

// Identity, then translated to (x, y + lift, 0).
void place_lifted(uint32_t record, float lift) {
    float* m = math::current_matrix();
    for (int i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.0f : 0.0f;
    const float x = load<float>(record + kRecordPosition);
    const float y = load<float>(record + kRecordPosition + 4) + lift;
    math::store_column(m, 3, math::transform(m, {x, y, 0.0f, 1.0f}));
}

void draw_group(uint32_t section, uint32_t models, float lift, bool lifted, uint32_t savedBytes) {
    math::require_single_moves("stadium draw_group entered with FPSCR.SZ=1");
    const uint32_t index = group_index(section);
    uint32_t record = load<uint32_t>(kObjectTable + 4 * index);
    uint32_t model = models + 2 * index;
    GuestFrame frame(savedBytes);
    for (int i = 0; i < kObjectsPerGroup; ++i, record += kRecordSize, model += 2) {
        if (lifted)
            place_lifted(record, lift);
        else
            place_at(record);
        math::rotate_current_y(load<uint16_t>(record + kRecordHeading));
        call_game(kDrawModel, static_cast<uint32_t>(load<int16_t>(model)));
    }
}

// The saved registers of the two shapes of drawer: r10..r13 and pr, plus fr14/fr15 for the lifted ones.
constexpr uint32_t kPlainFrame = 20, kLiftedFrame = 28;
constexpr float kLiftHigh = 0x1.999998p-2f;    // 0.4 (0x3ECCCCCC)
constexpr float kLiftLow = 0x1.999998p-3f;     // 0.2 (0x3E4CCCCC)

}  // namespace

void draw_trio_17075c(uint32_t section) { draw_group(section, 0x0C17075C, 0.0f, false, kPlainFrame); }
void draw_trio_1718cc(uint32_t section) { draw_group(section, 0x0C1718CC, 0.0f, false, kPlainFrame); }
void draw_trio_1712ec(uint32_t section) { draw_group(section, 0x0C1712EC, 0.0f, false, kPlainFrame); }
void draw_trio_170d6c(uint32_t section) { draw_group(section, 0x0C170D6C, 0.0f, false, kPlainFrame); }
void draw_trio_models(uint32_t section, uint32_t models) { draw_group(section, models, 0.0f, false, kPlainFrame); }
void draw_trio_172554(uint32_t section) { draw_group(section, 0x0C172554, kLiftHigh, true, kLiftedFrame); }
void draw_trio_16f3a4(uint32_t section) { draw_group(section, 0x0C16F3A4, kLiftLow, true, kLiftedFrame); }
void draw_trio_16ef84(uint32_t section) { draw_group(section, 0x0C16EF84, kLiftLow, true, kLiftedFrame); }

}  // namespace vs2::game::stadium

VS2_GAME_FUNCTION(0x0C0FAE80, stadium_draw_object_trio_17075c, game::stadium::draw_trio_17075c)
VS2_GAME_FUNCTION(0x0C0FB554, stadium_draw_object_trio_1718cc, game::stadium::draw_trio_1718cc)
VS2_GAME_FUNCTION(0x0C0FB5DA, stadium_draw_object_trio_1712ec, game::stadium::draw_trio_1712ec)
VS2_GAME_FUNCTION(0x0C0FB662, stadium_draw_object_trio_170d6c, game::stadium::draw_trio_170d6c)
VS2_GAME_FUNCTION(0x0C0FCDF4, stadium_draw_object_trio_param, game::stadium::draw_trio_models)
VS2_GAME_FUNCTION(0x0C0FBA04, stadium_draw_object_trio_172554, game::stadium::draw_trio_172554)
VS2_GAME_FUNCTION(0x0C0FA5C2, stadium_draw_object_trio_16f3a4, game::stadium::draw_trio_16f3a4)
VS2_GAME_FUNCTION(0x0C0FA518, stadium_draw_object_trio_16ef84, game::stadium::draw_trio_16ef84)
