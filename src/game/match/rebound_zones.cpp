// Checking a moving object against the side rebound zones (run by match_step_moving_object).
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "gfx/vector_unit.h"

namespace vs2::game::match {
namespace {

constexpr uint32_t kReboundBox = 0x0C0735BC;  // ball_rebound_box(object, flag; depth, bounce, line)

constexpr uint32_t kObjectX = 44, kObjectZ = 52;  // floats
constexpr float kSideLine = 0x1.368106p+5f;       // game value 38.8129997 (0x421B4083)
constexpr float kFirstZoneEnd = 0x1.a19998p+5f;   // game value 52.1999969 (0x4250CCCC)
constexpr float kZoneStep = 9.0f;
constexpr float kZoneWidth = -7.0f;               // added to the zone's outer edge
constexpr float kBoxDepth = 100.0f;
constexpr float kBounce = 0x1.50a3d6p+0f;         // game value 1.31499994 (0x3FA851EB)
constexpr int32_t kZoneCount = 5;
constexpr int32_t kReboundFlag = 1;

}  // namespace

// ball_rebound_zone_scan @0C075C68: beyond the side line (|z| > 38.813) the object's |x| is tested against five
// zones from 52.2 down in steps of 9, each 7 wide; inside one, ball_rebound_box handles the rebound and the scan
// ends. Its float moves are single moves; its one caller runs with FPSCR.SZ = 0 (FPU-mode audit) and switches no
// mode.
void rebound_zone_scan(uint32_t object) {
    gfx::vector_unit::require_single_moves("ball_rebound_zone_scan");
    GuestFrame frame(28);   // two registers, four floats and pr
    if (!(std::fabs(load<float>(object + kObjectZ)) > kSideLine)) return;
    float zoneEnd = kFirstZoneEnd;
    for (int32_t zone = 0; zone < kZoneCount; ++zone, zoneEnd = zoneEnd - kZoneStep) {
        if (std::fabs(load<float>(object + kObjectX)) > zoneEnd) continue;
        if (zoneEnd + kZoneWidth > std::fabs(load<float>(object + kObjectX))) continue;
        call_game(kReboundBox, object, kReboundFlag, kBoxDepth, kBounce, kSideLine);
        return;
    }
}

}  // namespace vs2::game::match

VS2_GAME_FUNCTION(0x0C075C68, ball_rebound_zone_scan, game::match::rebound_zone_scan)
