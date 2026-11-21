// Where the camera's subject stands relative to the screen, and the follow value (+0x78) the camera then eases
// toward (camera_smooth_follow reads it).
//
// The subject record (r4) is the one camera_pick_follow_target works on: +0x18/+0x20 its x/z on the pitch, +0x2C
// a float the states compare, +0x5D a mode byte, +0x88 a frame count, +0xB0 its state code, +0xCE a second code.
// The classification byte +0x84 is 2 when the followed player is off the screen (or the subject is outside the
// camera zone), 1 when well inside it and 0 in the band near its edge.
//
// Register protocol. The original keeps 2.0, 0.0, 1.0 and a distance in fr12..fr15 (saved on entry, restored on
// exit); here they are locals. camera_project_point multiplies through math_mtx_postmultiply, which copies the
// caller's fr12 to FPUL and restores fr12..fr15 into the bank it leaves in front: the original's fr12 is still the
// entry value there, as here, so FPUL agrees, and the other three are restored over by the original's epilogue.
// Its other callees (camera_outside_zone, camera_get_focal, gfx_get_state_0c362248, camera_pick_follow_target)
// take only the arguments passed here (bank-aware liveness); the planar distances go through fipr
// (planar_length_squared), as the original computes them.
#include <cmath>
#include <cstdint>

#include "abi.h"
#include "gfx/vector_unit.h"
#include "guest.h"

namespace vs2::game::camera {
namespace {

constexpr uint32_t kPickFollowTarget = 0x0C0BA0EC;   // camera_pick_follow_target(subject)
constexpr uint32_t kOutsideZone = 0x0C07A436;        // camera_outside_zone(x, z) -> byte
constexpr uint32_t kGraphicsState = 0x0C114238;      // gfx_get_state_0c362248() -> view
constexpr uint32_t kFocal = 0x0C1147B6;              // camera_get_focal() -> float
constexpr uint32_t kProjectPoint = 0x0C10CE0C;       // camera_project_point(view, &x, &y, x, y, z, offset, focal)

// The subject record.
constexpr uint32_t kSubjectX = 0x18, kSubjectZ = 0x20, kSubjectValue = 0x2C;
constexpr uint32_t kSubjectModeByte = 0x5D;          // u8: 1 decides the class from the sign of +0x2C
constexpr uint32_t kFollowValue = 0x78;              // float: the value camera_smooth_follow eases toward
constexpr uint32_t kFollowFallback = 0x7C;           // float: kept for class 0
constexpr uint32_t kSubjectClass = 0x84;             // u8
constexpr uint32_t kSubjectFrames = 0x88;            // u32
constexpr uint32_t kSubjectState = 0xB0;             // u8
constexpr uint32_t kSubjectCode = 0xCE;              // u8

constexpr uint8_t kClassNearEdge = 0, kClassInside = 1, kClassOutside = 2;

// Context words and the player lookup: a team record (context +76 / +80, or the one the state record's +36 picks)
// names a player by its +776 index into the context's player table (+196).
constexpr uint32_t kCtxWorld = 4, kCtxState = 8, kCtxTeams = 76, kCtxPlayers = 196, kCtxClock = 52;
constexpr uint32_t kStateTeam = 36, kTeamPlayer = 776, kWorldBall = 14488, kClockPhase = 16;
constexpr uint32_t kPlayerPosition = 1136;           // x, y, z
constexpr uint32_t kBallHeight = 12;

constexpr float kScreenHalfWidth = 320.0f, kScreenHalfHeight = 240.0f, kInnerHalfHeight = 180.0f;

uint32_t team_player(ContextPointer context, uint32_t team) {
    return load<uint32_t>(context.address + kCtxPlayers + 4 * load<uint32_t>(team + kTeamPlayer));
}

float planar_distance_squared(uint32_t subject, uint32_t player) {
    const float dz = load<float>(player + kPlayerPosition + 8) - load<float>(subject + kSubjectZ);
    const float dx = load<float>(player + kPlayerPosition) - load<float>(subject + kSubjectX);
    return gfx::vector_unit::planar_length_squared(dx, dz);
}

bool outside_zone(uint32_t subject) {
    return (call_game<uint32_t>(kOutsideZone, load<float>(subject + kSubjectX), load<float>(subject + kSubjectZ)) &
            0xFF) != 0;
}

// The player the camera classifies: in state 3 the farther (planar distance) of the two teams' players - the second
// one only when strictly farther - else the player of the team the state record picks.
uint32_t followed_player(ContextPointer context, uint32_t subject) {
    if (load<uint8_t>(subject + kSubjectState) != 2 && load<uint8_t>(subject + kSubjectState) == 3) {
        const uint32_t teams = context.address + kCtxTeams;
        const uint32_t first = team_player(context, load<uint32_t>(teams));
        const uint32_t second = team_player(context, load<uint32_t>(teams + 4));
        const float firstDistance = planar_distance_squared(subject, first);
        const float secondDistance = planar_distance_squared(subject, second);
        return secondDistance > firstDistance ? second : first;
    }
    const uint32_t state = load<uint32_t>(context.address + kCtxState);
    const uint32_t team = load<uint32_t>(context.address + kCtxTeams + 4 * load<uint32_t>(state + kStateTeam));
    return team_player(context, team);
}

// The class of a projected point: behind the camera or off the screen 2; inside the inner box (|x| <= 240,
// |y| <= 180) 1; within |x| <= 240 and 180 < |y| the original's test also gives 1 when |y| > 240, which the screen
// test has already excluded; otherwise 0.
uint8_t classify_projection(float depth, float x, float y) {
    if (depth > 0.0f) return kClassOutside;
    if (std::fabs(x) > kScreenHalfWidth) return kClassOutside;
    if (std::fabs(y) > kScreenHalfHeight) return kClassOutside;
    if (std::fabs(x) > kScreenHalfHeight && !(std::fabs(x) > kScreenHalfWidth)) return kClassNearEdge;
    if (!(std::fabs(y) > kInnerHalfHeight)) return kClassInside;
    if (std::fabs(y) > kScreenHalfHeight) return kClassInside;
    return kClassNearEdge;
}

// Projects the followed player's position and returns its class. The two output words are the frame's first two;
// their addresses stay pushed while the view and the focal length are fetched, as in the original.
uint8_t project_player(uint32_t frameBase, uint32_t player) {
    const uint32_t outX = frameBase, outY = frameBase + 4;
    uint32_t view;
    float focal;
    {
        PushedWords outputs{outY, outX};
        view = call_game<uint32_t>(kGraphicsState);
        PushedWords viewWord{view};
        focal = call_game<float>(kFocal);
    }
    const float x = load<float>(player + kPlayerPosition), y = load<float>(player + kPlayerPosition + 4);
    const float z = load<float>(player + kPlayerPosition + 8);
    const float depth = call_game<float>(kProjectPoint, view, outX, outY, x, y, z, 0.0f, focal);
    return classify_projection(depth, load<float>(outX), load<float>(outY));
}

struct FollowChoice {
    float outside, inside;    // the follow value for class 2 and for class 1
};

// The follow values of the subject states 2 and 3 (others: 21 and 15), from the subject's x/z and +0x2C.
FollowChoice follow_choice(uint32_t subject, float base) {
    constexpr float kOutsideDefault = 21.0f, kInsideDefault = 15.0f;
    const float z = load<float>(subject + kSubjectZ);
    const uint8_t state = load<uint8_t>(subject + kSubjectState);
    if (state == 2) {
        float a, b;    // added to 15.5 and 11.3
        if (load<float>(subject + kSubjectValue) > 32.0f) {
            b = base + 2.0f;
            a = base + -2.5f;
        } else if (!(z > -17.0f)) {
            const bool outside = outside_zone(subject);
            b = outside ? 13.0f : 5.5f;
            a = outside ? 10.0f : 4.0f;
        } else if (std::fabs(load<float>(subject + kSubjectX)) > 0x1.D11EB8p+4f) {    // 29.07 (0x41E88F5C)
            b = 8.5f, a = 7.0f;
        } else if (!(z > 0.0f)) {
            b = 2.0f, a = 2.0f;
        } else {
            a = 0.0f, b = 0.0f;
        }
        return {a + 15.5f, b + 0x1.699998p+3f};    // 11.3 (0x4134CCCC)
    }
    if (state == 3) {
        float a, b;    // added to 21 and 15
        if (z > 27.0f) {
            b = 1.0f, a = -3.0f;
        } else if (!(z > -22.0f)) {
            b = 5.0f, a = 5.0f;
        } else {
            a = 0.0f, b = 0.0f;
        }
        return {a + kOutsideDefault, b + kInsideDefault};
    }
    return {kOutsideDefault, kInsideDefault};
}

}  // namespace

// camera_classify_target(subject): in subject states 10 and 16 camera_pick_follow_target decides; states 9 and 12
// and clock phase 3 set fixed values. Otherwise the subject is classified (outside the camera zone, or by where the
// followed player projects), adjusted for state 2 after 60 frames and for mode byte 1, and the follow value is
// chosen by class, then limited near the far end (z + value <= 45.3), raised while the ball is above 1 (17 plus
// 3 or 2.5 times its height), scaled by 0.4 in clock phase 11 (unless the code byte is 16) and kept at least 1.
void classify_target(uint32_t subject, ContextPointer context) {
    // r9..r13, fr12..fr15, pr and 8 bytes of locals (the projected x and y)
    GuestFrame frame(5 * 4 + 4 * 4 + 4 + 8);
    const uint8_t state = load<uint8_t>(subject + kSubjectState);
    if (state == 10 || state == 16) {
        call_game(kPickFollowTarget, subject);
        return;
    }
    if (state == 9) {
        store<float>(subject + kFollowValue, 6.0f);
        store<uint8_t>(subject + kSubjectClass, kClassInside);
        return;
    }
    if (state == 12) {
        store<float>(subject + kFollowValue, 25.0f);
        store<uint8_t>(subject + kSubjectClass, kClassOutside);
        return;
    }
    const uint32_t clock = load<uint32_t>(context.address + kCtxClock);
    if (load<int16_t>(clock + kClockPhase) == 3) {
        store<float>(subject + kFollowValue, 22.0f);
        store<float>(subject + kFollowFallback, 22.0f);
        store<uint8_t>(subject + kSubjectClass, kClassInside);
        return;
    }

    float base;    // 2.0 when outside the zone, else 0.0
    if (outside_zone(subject)) {
        store<uint8_t>(subject + kSubjectClass, kClassOutside);
        base = 2.0f;
    } else {
        const uint32_t player = followed_player(context, subject);
        store<uint8_t>(subject + kSubjectClass, project_player(frame[0], player));
        base = 0.0f;
    }

    if (load<uint8_t>(subject + kSubjectState) == 2 && load<uint32_t>(subject + kSubjectFrames) > 60 &&
        !outside_zone(subject)) {
        store<uint8_t>(subject + kSubjectClass, kClassInside);
    }
    if (load<uint8_t>(subject + kSubjectModeByte) == 1) {
        store<uint8_t>(subject + kSubjectClass, load<float>(subject + kSubjectValue) > 0.0f ? kClassInside
                                                                                              : kClassOutside);
    }

    const FollowChoice choice = follow_choice(subject, base);
    const uint8_t cls = load<uint8_t>(subject + kSubjectClass);
    if (cls == kClassOutside)
        store<float>(subject + kFollowValue, choice.outside);
    else if (cls == kClassInside)
        store<float>(subject + kFollowValue, choice.inside);
    else if (cls == kClassNearEdge)
        store<float>(subject + kFollowValue, load<float>(subject + kFollowFallback));

    constexpr float kFarLimit = 0x1.6A6666p+5f;    // 45.3 (0x42353333)
    if (load<float>(subject + kSubjectZ) + load<float>(subject + kFollowValue) > kFarLimit) {
        store<float>(subject + kFollowValue, -load<float>(subject + kSubjectZ) + kFarLimit);
    }

    const auto ballHeight = [&] {
        return load<float>(load<uint32_t>(load<uint32_t>(context.address + kCtxWorld) + kWorldBall) + kBallHeight);
    };
    if (ballHeight() > 1.0f) {
        const float rate = load<float>(subject + kSubjectZ) > 0x1.419998p+4f ? 3.0f : 2.5f;    // 20.1 (0x41A0CCCC)
        store<float>(subject + kFollowValue, ballHeight() * rate + 17.0f);
    }

    if (load<int16_t>(load<uint32_t>(context.address + kCtxClock) + kClockPhase) == 11 &&
        load<uint8_t>(subject + kSubjectCode) != 16) {
        constexpr uint32_t kCloseUpBits = 0x3ECCCCCC;    // 0.4
        constexpr float kCloseUp = 0x1.999998p-2f;
        g_cpu.fpul = kCloseUpBits;    // the original loads the factor through FPUL
        store<float>(subject + kFollowValue, load<float>(subject + kFollowValue) * kCloseUp);
    }
    if (1.0f > load<float>(subject + kFollowValue)) store<float>(subject + kFollowValue, 1.0f);
}

}  // namespace vs2::game::camera

VS2_GAME_FUNCTION(0x0C0794AE, camera_classify_target, game::camera::classify_target)
