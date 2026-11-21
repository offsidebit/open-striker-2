// Per-frame visibility and level of detail of a player model: the player is projected with the camera, hidden when
// off screen or too close, and otherwise given a detail level (byte +19) and a draw mask (+32) from the camera
// distance, the camera mode and the match phase.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "player/context.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSlotInMatchMode = 0x0C0E111C;   // player_slot_in_match_mode(player) (reads the context)
constexpr uint32_t kVisibilityGate = 0x0C0E12BC;    // player_vis_check_gate(player)
constexpr uint32_t kTypeIsSpecial = 0x0C0E132A;     // player_type_is_special(record)
constexpr uint32_t kGetMatrixBlock = 0x0C11442C;    // gfx_get_matrix_block() -> the camera's view matrix
constexpr uint32_t kGetFocal = 0x0C1147B6;          // camera_get_focal()
constexpr uint32_t kProjectPoint = 0x0C10CE0C;      // camera_project_point(view, &x, &y, x, y, z, depthOffset, focal)

// Game globals the decisions read.
constexpr uint32_t kSkipGateFlag = 0x0C285C29;       // s8: non-zero skips the visibility gate; also a level rule
constexpr uint32_t kHalfLevelFlag = 0x0C285C2B;      // s8: non-zero -> one side only, levels by role
constexpr uint32_t kCrowdRuleFlag = 0x0C285C2C;      // s8: non-zero -> near-count thresholds without the clock window
constexpr uint32_t kFarDistance = 0x0C285C50;        // float
constexpr uint32_t kMidDistance = 0x0C285C48;        // float
constexpr uint32_t kNearDistance = 0x0C285C4C;       // float
constexpr uint32_t kReplayMode = 0x0C29E168;         // s8: 5 has its own rules
constexpr uint32_t kReplayKind = 0x0C285C34;         // word
constexpr uint32_t kClockWord = 0x0C29E19E;          // u16
constexpr uint32_t kFormationRows = 0x0C12E7FC;      // 3-byte rows by formation slot; byte 0 is a team list index
// Rows of 44 bytes by camera index: three u16 counts of nearer players at +0x0C140EB2/B4/B6 (row of index - 1).
constexpr uint32_t kNearCountRows = 0x0C140EB2;
constexpr uint32_t kNearCountRowSize = 44;

// Words of the match context (r14) used here besides context.h's.
constexpr uint32_t kCtxWorld = 0x04;     // world record; its word +14488 is the ball record
constexpr uint32_t kCtxCamera = 0x1C;    // camera record: position x/y/z at +0/+4/+8, mode u8 +176, index s16 +210
constexpr uint32_t kWorldBall = 14488;
constexpr uint32_t kCameraMode = 176, kCameraIndex = 210;
constexpr uint32_t kClockPhase = 16;     // s16 in the context's +0x34 record: the match phase
constexpr uint32_t kClockMode = 4;       // s16 in the same record
constexpr uint32_t kClockTicks = 32;     // s32 in the same record

// Draw masks stored at +32.
constexpr uint32_t kMaskNone = 0;
constexpr uint32_t kMaskBasic = 0xFFFFFE00;
constexpr uint32_t kMaskFull = 0xEE73FE00;
constexpr uint32_t kMaskNear = 0xEE73DC00;
constexpr uint32_t kMaskFar = 0xEE739800;
constexpr uint32_t kMaskKeeperClose = 0xEF7BFE00;

constexpr uint32_t kFlagInView = 0x2000, kFlagDrawn = 0x4000;
constexpr uint8_t kLevelHidden = 4;

// The fields of a player record this code uses.
class VisiblePlayer : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int8_t number() const { return load<int8_t>(at(12)); }           // index in the context's player table
    int8_t role() const { return load<int8_t>(at(13)); }             // role code (0, 3, 4, 6+, 10 are special)
    int8_t side() const { return load<int8_t>(at(14)); }             // team index (context +76)
    int8_t formationSlot() const { return load<int8_t>(at(16)); }
    void setLevel(uint8_t level) const { store<uint8_t>(at(19), level); }
    int8_t level() const { return load<int8_t>(at(19)); }
    uint32_t flags() const { return load<uint32_t>(at(24)); }
    void setFlags(uint32_t value) const { store<uint32_t>(at(24), value); }
    void setMask(uint32_t mask) const { store<uint32_t>(at(32), mask); }
    int8_t flags83() const { return load<int8_t>(at(83)); }          // bit 4: always basic detail
    float x() const { return load<float>(at(1136)); }
    float z() const { return load<float>(at(1144)); }
    uint32_t squad() const { return load<uint32_t>(at(0xD00)); }     // the player's team-side record
    void setCameraDistance(float d) const { store<float>(at(3768), d); }
    int8_t hidden() const { return load<int8_t>(at(3772)); }         // sticky "hide" requests
    void setHidden(uint8_t value) const { store<uint8_t>(at(3772), value); }
    int8_t hiddenReplay() const { return load<int8_t>(at(3773)); }
    void setHiddenReplay(uint8_t value) const { store<uint8_t>(at(3773), value); }
    void setActive(uint8_t value) const { store<uint8_t>(at(3775), value); }
};

uint32_t context_record(ContextPointer context, uint32_t offset) { return context_word(context, offset); }

// a . a over four components, as fipr computes it (the w term included).
float dot4_self(float x, float y, float z, float w) { return x * x + y * y + z * z + w * w; }

}  // namespace

// Number of the other players (table at context +196, 22 entries) flagged in view whose squared distance from the
// camera is smaller than this player's; both measured from a point 1.0 above the ground.
int32_t count_nearer_to_camera(ContextPointer context, uint32_t player) {
    constexpr int32_t kPlayers = 22;
    const uint32_t camera = context_record(context, kCtxCamera);
    const float cameraX = load<float>(camera), cameraY = load<float>(camera + 4), cameraZ = load<float>(camera + 8);
    const VisiblePlayer self(player);
    const float own = dot4_self(self.x() - cameraX, 1.0f - cameraY, self.z() - cameraZ, 0.0f);

    int32_t nearer = 0;
    for (int32_t i = 0; i < kPlayers; ++i) {
        if (self.number() == i) continue;
        const VisiblePlayer other(context_record(context, kCtxPlayers + 4 * i));
        if ((other.flags() & kFlagInView) != kFlagInView) continue;
        const float d = dot4_self(other.x() - cameraX, 1.0f - cameraY, other.z() - cameraZ, 0.0f);
        if (own > d) ++nearer;
    }
    return nearer;
}

void update_visibility(ContextPointer context, uint32_t player) {
    constexpr float kEyeHeight = 0x1.CCCCCCp-1f;          // 0.9 (0x3F666666)
    constexpr float kDepthOffset = -2.0f;
    constexpr float kMinDistance = 2.0f;
    constexpr float kScreenHalfHeight = 240.0f;
    constexpr uint32_t kScreenHalfWidth = 0x0C0E0C90;     // float 320, patched by the widescreen mode
    constexpr float kCloseHalfWidth = 170.0f, kCloseHalfHeight = 140.0f;
    constexpr float kMinSquaredLength = 0x1.AD7F28p-24f;  // 1e-7 (0x33D6BF94)
    constexpr float kLaneScaleA = 0x1.208F5Cp+5f;         // 36.07 (0x421047AE)
    constexpr float kLaneScaleB = 14.0f;

    const SavedMacl savedMacl;    // the original saves and restores MACL around its multiplies
    const VisiblePlayer p(player);
    const int32_t side = p.side();
    const uint32_t team = context_record(context, kCtxTeams + 4 * side);
    const uint32_t squad = p.squad();
    const uint32_t options = context_record(context, kCtxOptions);
    const uint32_t clock = context_record(context, kCtxClock);

    // Highlighted: the options' selected side is this side and its flag word has bit 0x20.
    bool highlighted = false;
    if (static_cast<int32_t>(load<uint8_t>(options + 35)) == side)
        highlighted = (load<uint32_t>(options + 64 + 36 * side) & 0x20) == 0x20;

    const uint32_t camera = context_record(context, kCtxCamera);
    const float distance = std::sqrt(dot4_self(p.x() - load<float>(camera), kEyeHeight - load<float>(camera + 4),
                                               p.z() - load<float>(camera + 8), 0.0f));
    p.setCameraDistance(distance);

    GuestFrame frame(64);    // saved registers, pr, macl and 24 bytes of locals
    const int32_t inMatchMode = call_game<int32_t>(kSlotInMatchMode, player);
    int32_t gate = 0;
    if (load<int16_t>(clock + kClockPhase) != 9 && load<int8_t>(kSkipGateFlag) == 0)
        gate = call_game<int32_t>(kVisibilityGate, player);
    p.setActive(inMatchMode != 0 || gate != 0 ? 1 : 0);

    // Project the eye point; the screen coordinates land in two locals.
    const uint32_t screenXAddress = frame[8], screenYAddress = frame[12];
    uint32_t view;
    float focal;
    {
        const PushedWords outputs{screenYAddress, screenXAddress};
        view = call_game<uint32_t>(kGetMatrixBlock);
        const PushedWords savedView{view};
        focal = call_game<float>(kGetFocal);
    }
    const float depth = call_game<float>(kProjectPoint, view, screenXAddress, screenYAddress, p.x(), kEyeHeight, p.z(),
                                         kDepthOffset, focal);
    const float screenX = load<float>(screenXAddress), screenY = load<float>(screenYAddress);

    if (load<int8_t>(squad + 15) == 1) {
        p.setMask(kMaskNone);
        p.setFlags(p.flags() & ~kFlagDrawn);
        return;
    }

    const bool onScreen = !(std::fabs(screenX) > load<float>(kScreenHalfWidth)) &&
                          !(std::fabs(screenY) > kScreenHalfHeight) && !(depth > 0.0f) && distance > kMinDistance;
    if (!onScreen) {
        p.setFlags(p.flags() & ~kFlagInView);
        p.setLevel(kLevelHidden);
        if (inMatchMode != 0) {
            p.setMask(kMaskBasic);
        } else if (gate == 0) {
            p.setMask(kMaskNone);
            p.setFlags(p.flags() & ~kFlagDrawn);
            return;
        } else {
            p.setMask(highlighted ? kMaskFull : kMaskBasic);
        }
        p.setFlags(p.flags() | kFlagDrawn);
        return;
    }

    const auto set_detail = [&](uint8_t level, uint32_t mask) {
        p.setLevel(level);
        p.setMask(mask);
    };
    const auto near_detail = [&] { set_detail(1, kMaskNear); };
    const auto far_detail = [&](uint8_t level) { set_detail(level, kMaskFar); };
    const auto basic_detail = [&](uint8_t level) { set_detail(level, kMaskBasic); };
    const auto full_detail = [&](uint8_t level) { set_detail(level, kMaskFull); };
    // The two endings: a hide request forces level 0 with the basic mask; both flags are set.
    const auto finish = [&](bool checkReplayHide) {
        if (p.hidden() != 0 || (checkReplayHide && p.hiddenReplay() != 0)) basic_detail(0);
        p.setFlags(p.flags() | kFlagInView | kFlagDrawn);
    };

    if (load<int16_t>(clock + kClockMode) == 1) {
        // Crowd mode: the level comes from how many players are nearer the camera.
        const uint8_t kind = load<uint8_t>(squad + 23);
        if (kind == 1 || kind == 2) {
            basic_detail(0);
        } else {
            enum class Detail { Hide, Near, Mid, Far } detail;
            const int16_t cameraIndex = load<int16_t>(camera + kCameraIndex);
            if (load<int8_t>(kCrowdRuleFlag) != 0) {
                if (load<uint32_t>(squad + 200) == 0) {
                    detail = Detail::Hide;
                } else if (load<int32_t>(squad + 200) == 1) {
                    detail = Detail::Near;
                } else {
                    const int32_t nearer = count_nearer_to_camera(context, player);
                    const uint32_t row = static_cast<uint32_t>(static_cast<uint16_t>(cameraIndex)) * kNearCountRowSize;
                    detail = nearer >= load<uint16_t>(kNearCountRows + 2 + row) ? Detail::Mid : Detail::Near;
                }
            } else {
                const int32_t clockWord = load<uint16_t>(kClockWord);
                if (clockWord > 450 && clockWord < 660) {
                    // Near detail for the player whose role matches the formation's listed team member.
                    const uint32_t sideTeam = context_record(context, kCtxTeams + 4 * p.side());
                    const uint8_t listIndex = load<uint8_t>(kFormationRows + 3 * p.formationSlot());
                    const uint32_t member = load<uint32_t>(sideTeam + 4 + 4 * listIndex);
                    const VisiblePlayer listed(context_record(context, kCtxPlayers + 4 * member));
                    detail = listed.role() == p.role() ? Detail::Near : Detail::Mid;
                } else {
                    const uint32_t row =
                        static_cast<uint32_t>(static_cast<uint16_t>(cameraIndex - 1)) * kNearCountRowSize;
                    if (!(count_nearer_to_camera(context, player) >= load<uint16_t>(kNearCountRows + row)))
                        detail = Detail::Hide;
                    else if (!(count_nearer_to_camera(context, player) >= load<uint16_t>(kNearCountRows + 2 + row)))
                        detail = Detail::Near;
                    else if (count_nearer_to_camera(context, player) >= load<uint16_t>(kNearCountRows + 4 + row))
                        detail = Detail::Far;
                    else
                        detail = Detail::Mid;
                }
            }
            switch (detail) {
                case Detail::Hide: p.setHidden(1); break;
                case Detail::Near: near_detail(); break;
                case Detail::Mid: far_detail(2); break;
                case Detail::Far: far_detail(3); break;
            }
        }
        finish(false);
        return;
    }

    // Whether the special-type check of the phase still applies (the paths that end there).
    bool checkSpecialType = false;
    const int16_t phase = load<int16_t>(clock + kClockPhase);
    const int8_t role = p.role();
    if (p.flags83() & 4) {
        basic_detail(0);
    } else if (highlighted) {
        if (inMatchMode == 0 && gate == 0 && distance > load<float>(kFarDistance))
            full_detail(3);
        else
            basic_detail(role == 3 ? 3 : 2);
    } else if (phase == 19 && (role == 0 || role == 4 || role == 10)) {
        p.setHidden(1);
    } else if (load<int8_t>(kHalfLevelFlag) != 0) {
        if (load<int8_t>(options + 10) != side) {
            p.setHidden(0);
            p.setMask(kMaskNone);
            p.setLevel(kLevelHidden);
            p.setFlags(p.flags() & ~kFlagDrawn & ~kFlagInView);
        } else if (role >= 6) {
            p.setHidden(1);
        } else {
            near_detail();
        }
    } else {
        const uint8_t cameraMode = load<uint8_t>(camera + kCameraMode);
        if (cameraMode == 17) {
            const bool earlyInOptionMode4 =
                load<uint8_t>(options + 11) == 4 && !(load<int32_t>(clock + kClockTicks) > 1440);
            if (earlyInOptionMode4) {
                far_detail(2);
            } else if (role >= 6) {
                p.setLevel(0);
                p.setMask(kMaskKeeperClose);
            } else {
                near_detail();
            }
        } else if (cameraMode == 19) {
            if (load<int32_t>(clock + kClockTicks) >= 670)
                full_detail(2);
            else
                basic_detail(0);
        } else if (cameraMode == 22 || phase == 21) {
            full_detail(1);
        } else if (inMatchMode != 0) {
            p.setHidden(1);
        } else {
            checkSpecialType = true;
            const float nearDistance = load<float>(kNearDistance);
            const bool beyondMid = distance > load<float>(kMidDistance);
            bool hide = false, decided = false;
            if (!beyondMid && (load<int8_t>(kReplayMode) == 5 || phase != 2)) {
                hide = true;
            } else if (gate != 0) {
                p.setHiddenReplay(1);
                decided = true;
            } else if (role == 0) {
                // A goalkeeper whose team code for the ball's half is 3.
                const uint32_t ball = load<uint32_t>(context_record(context, kCtxWorld) + kWorldBall);
                const int8_t code = load<float>(ball + 8) > 0.0f ? load<int8_t>(team + 60) : load<int8_t>(team + 61);
                if (code == 3) {
                    if (phase == 8 || phase == 9 || (load<uint32_t>(team + 740) & 0x60) != 0) {
                        hide = true;
                    } else {
                        basic_detail(distance > nearDistance ? 2 : 1);
                        decided = true;
                    }
                }
            }
            if (hide) {
                p.setHidden(1);
            } else if (!decided) {
                const float farDistance = load<float>(kFarDistance);
                if (phase == 9) {
                    // Distance to the lane point of the team selected by the control record.
                    const uint32_t control = context_record(context, kCtxControlRecord);
                    const uint32_t laneTeam = context_record(context, kCtxTeams + 4 * load<uint8_t>(control + 8));
                    const float laneX =
                        kLaneScaleA * load<float>(laneTeam + 72) + load<float>(laneTeam + 76) * kLaneScaleB;
                    const float dx = p.x() - laneX;
                    const float dz = p.z() - load<float>(camera + 8);
                    const float squared = dx * dx + dz * dz;
                    const float laneDistance = kMinSquaredLength > squared ? 0.0f : std::sqrt(squared);
                    if (!(laneDistance > load<float>(kNearDistance)))
                        near_detail();
                    else if (!(laneDistance > load<float>(kFarDistance)))
                        far_detail(2);
                    else
                        far_detail(3);
                } else if (load<int8_t>(kSkipGateFlag) != 0) {
                    if (!(distance > nearDistance))
                        near_detail();
                    else if (distance > farDistance)
                        far_detail(3);
                    else
                        far_detail(2);
                } else {
                    p.setLevel(distance > nearDistance ? (distance > farDistance ? 3 : 2) : 1);
                    p.setMask(kMaskFull);
                    if (load<int8_t>(kReplayMode) == 5 && load<int32_t>(kReplayKind) != 5 && p.level() == 3 &&
                        kCloseHalfWidth > std::fabs(screenX) && kCloseHalfHeight > std::fabs(screenY))
                        far_detail(2);
                }
            }
        }
    }

    if (checkSpecialType) {
        const int16_t phaseNow = load<int16_t>(clock + kClockPhase);
        if ((phaseNow == 10 || phaseNow == 19) && call_game<int32_t>(kTypeIsSpecial, squad) == 1) p.setMask(kMaskBasic);
    }
    finish(true);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0E057C, player_count_nearer_to_camera, game::player::count_nearer_to_camera)
VS2_GAME_FUNCTION(0x0C0E0AC8, player_update_visibility, game::player::update_visibility)
