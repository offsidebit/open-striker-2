// Per-frame update of a player's kick record: the distance to the kick target, the speed, three sub-updates and the
// sideways spin term.
#include <cmath>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/fields.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kSetSpeedByDistance = 0x0C0F742C;  // player_set_speed_by_distance(record, player)
constexpr uint32_t kKickUpdateA = 0x0C0F6358;         // player_kick_speed_by_object_kind(record, player)
constexpr uint32_t kKickUpdateB = 0x0C0F67C8;         // player_kick_angle_by_skill_and_power(record, player)
constexpr uint32_t kKickUpdateC = 0x0C0F6EF2;         // player_kick_curve_term_by_power(record, player)

// Kick record fields.
constexpr uint32_t kRecordTargetX = 32, kRecordTargetZ = 36;  // floats: the target point, when +92 is set
constexpr uint32_t kRecordSpin = 60;                          // float: 0, 2 or -2
constexpr uint32_t kRecordDistance = 64;                      // float: distance from the player to the target
constexpr uint32_t kRecordHasTarget = 92;                     // word: non-zero when +32/+36 hold the target
constexpr uint32_t kRecordSideFlag = 116;                     // word: set to 1 below

// Player fields.
constexpr uint32_t kPlayerFlags = 24;     // word; bit 1 picks the spin direction
constexpr uint32_t kPlayerSide = 14;      // s8: index into MatchContext::team
constexpr uint32_t kPlayerObject = 68;    // s16: index into MatchContext::object_array
constexpr uint32_t kPlayerX = 1136, kPlayerZ = 1144;

// Object fields.
constexpr uint32_t kObjectCode = 0;   // word; 159 is special
constexpr uint32_t kObjectKind = 17;  // u8; 61 and 62 are special
constexpr uint32_t kObjectState = 132, kObjectAngle = 136;  // words

constexpr uint32_t kTeamGoalLine = 72;  // float, scaled by kFieldScale: the x of the team's target point
constexpr float kFieldScale = 0x1.a4e9a2p+5f;   // 52.6140785 (0x425274D1)
constexpr float kMinSquared = 0x1.ad7f28p-24f;  // 9.9999994e-8 (0x33D6BF94)

constexpr uint32_t kCtxBall = 20, kCtxWorld = 4;
constexpr uint32_t kBallLatch = 280;      // s8 of the ball record

uint32_t player_object(const MatchContext& ctx, uint32_t player) {
    const int32_t index = load<int16_t>(player + kPlayerObject);
    return load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(index));
}

bool is_kind_61_or_62(uint32_t object) {
    const uint8_t kind = load<uint8_t>(object + kObjectKind);
    return kind == 61 || kind == 62;
}

// The code the original reaches with a branch after its last call (0C0F727E): the spin term +60. For objects of
// kind 61/62 in state 1..3 whose angle word is at most -16383 it is +2 or -2 (bit 1 of the player's flags picks
// -2); other kinds clear it; otherwise it is left alone. The object is looked up again here.
void update_spin(const MatchContext& ctx, uint32_t record, uint32_t player) {
    const uint32_t object = player_object(ctx, player);
    if (!is_kind_61_or_62(object)) {
        store<float>(record + kRecordSpin, 0.0f);
        return;
    }
    const uint32_t state = load<uint32_t>(object + kObjectState);
    if (state != 1 && state != 2 && state != 3) return;
    if (static_cast<int32_t>(load<uint32_t>(object + kObjectAngle)) > -16383) return;
    const bool reversed = ((load<uint32_t>(player + kPlayerFlags) >> 1) & 1) != 0;
    store<float>(record + kRecordSpin, reversed ? -2.0f : 1.0f + 1.0f);
}

// Curve rows of the kick rules: nine floats (36 bytes) each - {a, b, c} of the speed curve a * x^2 + b * x + c
// (kick_speed_a), {d, e} of the angle line x * d + e (kick_angle_b) and {f, g} of the term line x * f + g
// (kick_term_c), followed by two unused words.
constexpr uint32_t kCurveDefault = 0x0C16E6D8;
constexpr uint32_t kCurveLowPower = 0x0C16E6FC;   // kCurveDefault + 36: low powers
constexpr uint32_t kCurvesMode10 = 0x0C16E744;    // three rows used in mode 10, picked by the power and the kind

// The curve value, evaluated exactly as the original does: x * (a * x) + b * x + c.
float speed_curve(uint32_t table, float x) {
    const float a = load<float>(table), b = load<float>(table + 4), c = load<float>(table + 8);
    return x * (a * x) + b * x + c;
}

// Kick record fields read by the speed rules.
constexpr uint32_t kRecordSpeed = 52;    // float: the kick speed, at most kMaxSpeed
constexpr uint32_t kRecordPowerA = 68;   // float: kick power inputs (0..100 scale)
constexpr uint32_t kRecordPowerB = 72;
constexpr uint32_t kRecordMode = 88;     // u8
constexpr uint32_t kObjectBaseSpeed = 128;  // float of the player's object

constexpr uint32_t kPlayerOwner = 0xD00;   // word: the player's owner record
constexpr uint32_t kPlayerTeamSlot = 12;   // s8
constexpr uint32_t kOwnerFlags = 180;      // word
constexpr uint32_t kOwnerHeading = 244;    // s16 angle
constexpr uint32_t kOwnerAim = 640;        // s16 angle
constexpr uint32_t kWorldReference = 14488;     // pointer: record whose s16 +6 is an angle
constexpr uint32_t kWorldLimit = 14492;    // pointer: record whose float +20 caps the speed
constexpr uint32_t kWorldSide = 14504;     // word

void scale_speed(uint32_t record, float factor) {
    store<float>(record + kRecordSpeed, load<float>(record + kRecordSpeed) * factor);
}

int32_t angle_magnitude(int32_t angle) { return (angle >= 0 ? angle : -angle) & 0xFFFF; }

}  // namespace

// Stores the distance from the player to the kick target (+64; the record's own point when +92 is set, else the
// team's goal-line point (+72 * 52.61, 0)), 0 when the squared distance is below 1e-7. For objects of kind 61/62 or
// code 159 it then updates the speed and, when the ball latch is -2 and the world word +14504 / 11 equals the player's
// side, sets +116. Then the three kick sub-updates run and the spin term is updated.
void kick_record_update(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kFrameBytes = 16;  // r12, r13, fr12 and pr
    const MatchContext ctx(context);
    {
        const GuestFrame frame(kFrameBytes);
        const uint32_t object = player_object(ctx, player);
        const uint32_t team = ctx.team(load<int8_t>(player + kPlayerSide));

        float dx, dz;
        if (load<uint32_t>(record + kRecordHasTarget) == 0) {
            dx = load<float>(player + kPlayerX) - load<float>(team + kTeamGoalLine) * kFieldScale;
            dz = load<float>(player + kPlayerZ) + -0.0f;
        } else {
            dx = load<float>(player + kPlayerX) - load<float>(record + kRecordTargetX);
            dz = load<float>(player + kPlayerZ) - load<float>(record + kRecordTargetZ);
        }
        const float squared = dx * dx + dz * dz;
        store<float>(record + kRecordDistance, kMinSquared > squared ? 0.0f : std::sqrt(squared));

        if (is_kind_61_or_62(object) || load<uint32_t>(object + kObjectCode) == 159) {
            call_game<void>(kSetSpeedByDistance, record, player);
            const uint32_t ball = load<uint32_t>(context.address + kCtxBall);
            if (load<int8_t>(ball + kBallLatch) == -2) {
                const uint32_t world = load<uint32_t>(context.address + kCtxWorld);
                const int32_t quotient = game_div(static_cast<int32_t>(load<uint32_t>(world + kWorldSide)), 11);
                if (quotient == load<int8_t>(player + kPlayerSide)) store<uint32_t>(record + kRecordSideFlag, 1);
            }
        }
        call_game<void>(kKickUpdateA, record, player);
        call_game<void>(kKickUpdateB, record, player);
        call_game<void>(kKickUpdateC, record, player);
    }
    update_spin(ctx, record, player);
}

// Kick speed, first rule set (player_kick_speed_by_object_kind): the speed +52 for the player's object kind, at most 34.72.
//  * kinds 27, 28, 50, 54: a quadratic speed curve of the scaled power (+68, or +72 for object 159 when +68 is below
//    32), clamped and with curve rows chosen by the mode +88, the kind and the power; slow kicks of modes 0..3 by an
//    owner with flag bits 0xC are damped by 0.8, objects 167..170 by 0.85 or 0.8;
//  * kinds 61, 62: by the object's state +132 - fixed speeds (states 1..3, 5, others) adjusted by the angle between
//    the owner's aim and heading and capped by the world limit, or the curve of +72 (state 4);
//  * other kinds: the object's base speed +128.
void kick_speed_a(uint32_t record, uint32_t player, ContextPointer context) {
    const float kDamp = float_from_bits(0x3F4CCCCC);       // 0.79999995
    const float kDampLight = float_from_bits(0x3F666666);  // 0.9
    const float kDampObject = float_from_bits(0x3F599999); // 0.84999996
    const float kSlowSpeed = float_from_bits(0x41399999);  // 11.599999
    const float kMaxSpeed = float_from_bits(0x420AE38D);   // 34.722218
    constexpr float kPercent = 100.0f, kMinPower = 5.0f;
    const MatchContext ctx(context);

    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const uint32_t objectId = load<uint16_t>(player + kPlayerObject);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * objectId);
    const uint32_t world = ctx.world();
    const uint8_t kind = load<uint8_t>(object + kObjectKind);

    if (kind == 27 || kind == 28 || kind == 50 || kind == 54) {
        float x;
        uint32_t curve;
        if (load<uint8_t>(record + kRecordMode) == 10) {
            if (load<uint8_t>(object + kObjectKind) == 50) {
                x = load<float>(record + kRecordPowerA) * 40.0f / kPercent + kMinPower;
                curve = kCurvesMode10 + 72;
            } else {
                constexpr float kMaxPower = 25.0f;
                x = load<float>(record + kRecordPowerA) * kMaxPower / kPercent;
                if (kMinPower > x) {
                    x = kMinPower;
                } else if (x > kMaxPower) {
                    x = kMaxPower;
                }
                curve = 15.0f > x ? kCurvesMode10 : kCurvesMode10 + 36;
            }
            store<float>(record + kRecordSpeed, speed_curve(curve, x));
        } else {
            constexpr float kMaxPower = 36.0f;
            const float power = load<float>(record + kRecordPowerA);
            x = power * kMaxPower / kPercent;
            if (32.0f > power && static_cast<int32_t>(load<int16_t>(player + kPlayerObject)) == 159) {
                x = load<float>(record + kRecordPowerB) * kMaxPower / kPercent;
            }
            if (kMinPower > x) {
                x = kMinPower;
            } else if (x > kMaxPower) {
                x = kMaxPower;
            }
            const float slow = load<uint8_t>(object + kObjectKind) == 54 ? 20.0f : kSlowSpeed;
            if (!(slow > x)) {
                store<float>(record + kRecordSpeed, speed_curve(kCurveDefault, x));
            } else {
                if (!(static_cast<int32_t>(load<uint8_t>(record + kRecordMode)) > 3) && kSlowSpeed > x &&
                    (load<uint32_t>(owner + kOwnerFlags) & 0xC) != 0) {
                    x = x * kDamp;
                }
                store<float>(record + kRecordSpeed, speed_curve(kCurveLowPower, x));
                if (objectId == 167 || objectId == 168) {
                    scale_speed(record, kDampObject);
                } else if (objectId == 169 || objectId == 170) {
                    scale_speed(record, kDamp);
                }
            }
        }
    } else if (kind == 61 || kind == 62) {
        constexpr float kPowerThreshold = 10.0f;
        const uint32_t state = load<uint32_t>(object + kObjectState);
        if (state == 1 || state == 2 || state == 3) {
            const int32_t heading = load<int16_t>(owner + kOwnerHeading);
            const int32_t turn = static_cast<int16_t>(load<int16_t>(owner + kOwnerAim) - heading);
            store<float>(record + kRecordSpeed, float_from_bits(0x41CEAAA9));  // 25.83333
            const uint32_t reference = load<uint32_t>(world + kWorldReference);
            const int32_t towardsReference =
                static_cast<int16_t>(load<int16_t>(reference + 6) - load<int16_t>(owner + kOwnerHeading));
            if (angle_magnitude(towardsReference) < 8191) {
                if (angle_magnitude(turn) > 24575) {
                    scale_speed(record, kDamp);
                } else if (angle_magnitude(turn) > 16383) {
                    scale_speed(record, kDampLight);
                }
            }
            if (objectId == 205 || objectId == 209 || objectId == 213) {
                const float limit = load<float>(load<uint32_t>(world + kWorldLimit) + 20);
                if (load<float>(record + kRecordSpeed) > limit) {
                    store<float>(record + kRecordSpeed, load<float>(load<uint32_t>(world + kWorldLimit) + 20));
                }
            }
        } else if (state == 4) {
            float power;
            if (objectId == 897 || objectId == 898 || objectId == 899) {
                power = load<float>(record + kRecordPowerB) * 20.0f;
            } else if (objectId == 287 || objectId == 286) {
                const int32_t slot = load<int8_t>(player + kPlayerTeamSlot);
                const bool ownSide = static_cast<int32_t>(load<uint32_t>(world + kWorldSide)) == slot;
                power = load<float>(record + kRecordPowerB) * (ownSide ? 40.0f : 42.0f);
            } else {
                power = load<float>(record + kRecordPowerB) * 36.0f;
            }
            store<float>(record + kRecordSpeed, speed_curve(kCurveDefault, power / kPercent));
            if (objectId == 901 || objectId == 902 || objectId == 903) scale_speed(record, kDampLight);
        } else if (state == 5) {
            const bool weak = kPowerThreshold > load<float>(record + kRecordDistance);
            float speed;
            if (objectId == 882) {
                speed = weak ? float_from_bits(0x41DDAAA9) : float_from_bits(0x41E95554);  // 27.70833 / 29.166664
            } else if (objectId == 883 || objectId == 884) {
                speed = weak ? float_from_bits(0x41D1FFFE) : float_from_bits(0x41DDAAA9);  // 26.249996 / 27.70833
            } else {
                speed = weak ? float_from_bits(0x41B1C71B) : float_from_bits(0x41CC71C5);  // 22.22222 / 25.555552
            }
            store<float>(record + kRecordSpeed, speed);
        } else if (objectId == 268 || objectId == 269 || objectId == 270) {
            const bool weak = kPowerThreshold > load<float>(record + kRecordDistance);
            store<float>(record + kRecordSpeed, weak ? float_from_bits(0x41C271C6) : float_from_bits(0x41D5E38B));
        } else {
            store<float>(record + kRecordSpeed, load<float>(object + kObjectBaseSpeed) * float_from_bits(0x3F733333));
        }
    } else {
        store<float>(record + kRecordSpeed, load<float>(object + kObjectBaseSpeed));
    }

    if (load<float>(record + kRecordSpeed) > kMaxSpeed) store<float>(record + kRecordSpeed, kMaxSpeed);
}

// Kick angle, second rule set (player_kick_angle_by_skill_and_power): the angle word +44 (65536 units per turn) from the owner's skill +252,
// the kick power and the object's kind, state and id. Kinds 27, 28, 50 and 54 use a linear curve of the scaled power
// (the second half of a curve row, x * d + e) and, outside mode 10, add a skill- or power-dependent term; kinds 61 and
// 62 pick, by the object's state, its angle word +136 and its id, a fixed angle or a linear function of the skill per
// skill band; other kinds use one more band rule. Every computed angle goes through the original's float truncation.
void kick_angle_b(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kRecordAngle = 44;  // word
    constexpr uint32_t kOwnerSkill = 252;  // float
    const float kDegree = float_from_bits(0x43360B60);  // 182.04443: angle units per degree
    const auto degrees = [kDegree](float value) { return static_cast<int32_t>(op_ftrc(value * kDegree)); };
    const auto line = [](uint32_t row, float x) {  // the linear half of a curve row
        return x * load<float>(row + 12) + load<float>(row + 16);
    };
    constexpr float kPercent = 100.0f, kMinPower = 5.0f;
    const MatchContext ctx(context);

    const uint32_t owner = load<uint32_t>(player + kPlayerOwner);
    const int32_t objectIndex = load<int16_t>(player + kPlayerObject);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(objectIndex));
    const float skill = load<float>(owner + kOwnerSkill);
    const float skillLess2 = skill + -2.0f;
    const uint8_t kind = load<uint8_t>(object + kObjectKind);

    if (kind == 27 || kind == 28 || kind == 50 || kind == 54) {
        if (load<uint8_t>(record + kRecordMode) == 10) {
            float x;
            uint32_t row;
            if (load<uint8_t>(object + kObjectKind) == 50) {
                const float power = load<float>(record + kRecordPowerA);
                x = 28.0f - (44.0f > power ? 44.0f : power) * 3.0f / kPercent;
                row = kCurvesMode10 + 72;
            } else {
                constexpr float kMaxPower = 25.0f;
                x = load<float>(record + kRecordPowerA) * kMaxPower / kPercent;
                if (kMinPower > x) {
                    x = kMinPower;
                } else if (x > kMaxPower) {
                    x = kMaxPower;
                }
                row = 15.0f > x ? kCurvesMode10 : kCurvesMode10 + 36;
            }
            store<int32_t>(record + kRecordAngle, static_cast<int32_t>(op_ftrc(line(row, x))));
            return;
        }
        constexpr float kMaxPower = 36.0f;
        const float power = load<float>(record + kRecordPowerA);
        float x = power * kMaxPower / kPercent;
        if (32.0f > power && load<int16_t>(player + kPlayerObject) == 159) {
            x = load<float>(record + kRecordPowerB) * kMaxPower / kPercent;
        }
        const int16_t id = load<int16_t>(player + kPlayerObject);
        if (id == 164) {
            x = x * float_from_bits(0x3F8CCCCC);  // 1.0999999
        } else if (id == 166) {
            x = x * float_from_bits(0x3F999999);  // 1.1999999
        } else if (id == 871) {
            x = x * float_from_bits(0x3FA66666);  // 1.3
        } else if (id == 872) {
            x = x * float_from_bits(0x3FB33333);  // 1.4
        }
        if (kMinPower > x) {
            x = kMinPower;
        } else if (x > kMaxPower) {
            x = kMaxPower;
        }
        const float slow = load<uint8_t>(object + kObjectKind) == 54 ? 20.0f : float_from_bits(0x41399999);
        const uint32_t row = slow > x ? kCurveLowPower : kCurveDefault;
        store<int32_t>(record + kRecordAngle, static_cast<int32_t>(op_ftrc(line(row, x))));

        int32_t extra;
        constexpr float kStrongPower = 80.0f;
        if (kStrongPower > load<float>(record + kRecordPowerA) || load<uint8_t>(object + kObjectKind) == 50) {
            extra = 145;
        } else if (load<uint8_t>(object + kObjectKind) == 54) {
            extra = static_cast<int32_t>(
                op_ftrc((load<float>(record + kRecordPowerA) + -80.0f) * float_from_bits(0x42449BA4)));  // 49.151993
        } else {
            const float kSkillLimit = float_from_bits(0x41D370A4);  // 26.43
            const float ownerSkill = load<float>(owner + kOwnerSkill);
            if (ownerSkill > kSkillLimit) {
                extra = 0;
            } else {
                float lack = (-ownerSkill + kSkillLimit) * 6.0f / kSkillLimit;
                if (lack > 3.0f) lack = 3.0f;
                extra = degrees(lack);
            }
        }
        store<int32_t>(record + kRecordAngle, load<int32_t>(record + kRecordAngle) + extra);
        return;
    }

    int32_t angle;
    if (kind == 61 || kind == 62) {
        const float weakSkill = (skill + -5.0f) * 2.0f;  // kept in a stack slot by the original
        const uint32_t id = load<uint16_t>(player + kPlayerObject);
        const uint32_t state = load<uint32_t>(object + kObjectState);
        const auto raised = [object] { return static_cast<int32_t>(load<uint32_t>(object + kObjectAngle)) > -16383; };
        const float c06 = float_from_bits(0x3F199999), c04 = float_from_bits(0x3ECCCCCC);
        const float c02 = float_from_bits(0x3E4CCCCC);
        // States 2 and 3 with a lowered angle, and the middle band of state 1, share this rule.
        const auto lowered_rule = [&](float mid) {
            if (5.0f > skill) return -364;
            if (10.0f > skill) return degrees(float_from_bits(0x3FCCCCCC) * (skill + -5.0f) + -2.0f);  // 1.6
            if (20.0f > skill) return degrees(mid);
            return 2002;
        };
        if (state == 1) {
            if (!raised()) {
                if (5.0f > skill) {
                    angle = -364;
                } else if (10.0f > skill) {
                    angle = degrees(float_from_bits(0x3FCCCCCC) * (skill + -5.0f) + -2.0f);
                } else if (20.0f > skill) {
                    angle = degrees(c06 * (skill + -10.0f) + 6.0f);
                } else {
                    angle = 2184;
                }
            } else if (5.0f > skill) {
                angle = -1820;
            } else if (10.0f > skill) {
                angle = degrees(weakSkill + -10.0f);
            } else if (20.0f > skill) {
                angle = degrees(c04 * (skill + -10.0f) + 0.0f);
            } else {
                angle = 728;
            }
        } else if (state == 2 || state == 3) {
            if (!raised()) {
                angle = lowered_rule(0.5f * (skill + -10.0f) + 6.0f);
            } else if (state == 2) {
                if (5.0f > skill) {
                    angle = -2730;
                } else if (10.0f > skill) {
                    angle = degrees(weakSkill + -15.0f);
                } else if (20.0f > skill) {
                    angle = degrees(float_from_bits(0x3F333333) * (skill + -10.0f) + -5.0f);  // 0.7
                } else {
                    angle = 364;
                }
            } else if (5.0f > skill) {
                angle = -3640;
            } else if (10.0f > skill) {
                angle = degrees(weakSkill + -20.0f);
            } else if (20.0f > skill) {
                angle = degrees(1.0f * (skill + -10.0f) + -10.0f);
            } else {
                angle = 0;
            }
        } else if (state == 4) {
            if (id == 287 || id == 286 || id == 897 || id == 898 || id == 899) {
                const float scale = (id == 287 || id == 286) ? 36.0f : 25.0f;
                const float x = load<float>(record + kRecordPowerB) * scale / kPercent;
                angle = static_cast<int16_t>(op_ftrc(line(kCurveDefault, x)));
            } else if (id == 275) {
                if (2.0f > skill) {
                    angle = 1092;
                } else if (14.0f > skill) {
                    angle = degrees(float_from_bits(0x3E23D70A) * skillLess2 + 6.0f);  // 0.16
                } else {
                    angle = 1456;
                }
            } else if (id == 901 || id == 902 || id == 903) {
                if (2.0f > skill) {
                    angle = -3640;
                } else if (10.0f > skill) {
                    angle = degrees(1.0f * skillLess2 + -20.0f);
                } else {
                    angle = -2184;
                }
            } else if (id == 276) {
                if (2.0f > skill) {
                    angle = -3640;
                } else if (14.0f > skill) {
                    angle = degrees(float_from_bits(0x3FE66666) * skillLess2 + -20.0f);  // 1.8
                } else {
                    angle = 364;
                }
            } else if (2.0f > skill) {
                angle = -364;
            } else if (14.0f > skill) {
                angle = degrees(0.5f * skillLess2 + -2.0f);
            } else {
                angle = 728;
            }
        } else if (state == 5) {
            if (id == 282 || id == 283 || id == 284 || id == 285) {
                if (2.0f > skill) {
                    angle = 364;
                } else if (12.0f > skill) {
                    angle = degrees(c02 * skillLess2 + 2.0f);
                } else {
                    angle = 728;
                }
            } else if (id == 882 || id == 883 || id == 884) {
                if (2.0f > skill) {
                    angle = 728;
                } else if (12.0f > skill) {
                    angle = degrees(c04 * skillLess2 + 4.0f);
                } else {
                    angle = 1456;
                }
            } else if (5.0f > skill) {
                angle = 182;
            } else if (10.0f > skill) {
                angle = degrees(1.0f * (skill + -5.0f) + 1.0f);
            } else {
                angle = 1092;
            }
        } else if (state == 6) {
            if (2.0f > skill) {
                angle = -910;
            } else if (12.0f > skill) {
                angle = degrees(1.0f * skillLess2 + -5.0f);
            } else {
                angle = 910;
            }
        } else {
            const float skillLess4 = skill + -4.0f;
            if (id == 268 || id == 269 || id == 270) {
                if (2.0f > skill) {
                    angle = 728;
                } else if (12.0f > skill) {
                    angle = degrees(c06 * skillLess2 + 4.0f);
                } else {
                    angle = 1820;
                }
            } else if (id == 261 || id == 262) {
                if (4.0f > skill) {
                    angle = -182;
                } else if (14.0f > skill) {
                    angle = degrees(c02 * skillLess4 + -1.0f);
                } else {
                    angle = 182;
                }
            } else if (4.0f > skill) {
                angle = -364;
            } else if (14.0f > skill) {
                angle = degrees(float_from_bits(0x3FB33333) * skillLess4 + -2.0f);  // 1.4
            } else {
                angle = 1820;
            }
        }
    } else if (2.0f > skill) {
        angle = 364;
    } else if (12.0f > skill) {
        angle = degrees(float_from_bits(0x3F999999) * skillLess2 + 2.0f);  // 1.1999999
    } else {
        angle = 2548;
    }
    store<int32_t>(record + kRecordAngle, angle);
}

// Kick record +56 (a float term of the kick; its meaning is not established), third rule set (player_kick_curve_term_by_power): the
// last pair of a curve row (x * f + g) of the scaled power, for kinds 27, 28, 50 and 54 and, for some ids, kinds 61 and
// 62; then, unless the mode is 1 or 2, moved by a third of the difference between the scaled power and the distance
// +64 when the distance is short enough. The original keeps a constant 1 in a register and tests it before each
// clamp; the alternative clamp orders it guards can never run and are not reproduced.
void kick_term_c(uint32_t record, uint32_t player, ContextPointer context) {
    constexpr uint32_t kRecordTerm = 56;  // float
    constexpr float kPercent = 100.0f, kMinPower = 5.0f, kMaxPower = 34.0f;
    const auto line = [](uint32_t row, float x) { return x * load<float>(row + 20) + load<float>(row + 24); };
    const auto clamp_power = [](float x) {
        if (kMinPower > x) return kMinPower;
        if (x > kMaxPower) return kMaxPower;
        return x;
    };
    // The term moves by a third of (power - distance) when the distance is short; the test is kept as the original
    // writes it (the first part is implied by the second for ordinary values).
    const auto close_in = [record](float x) {
        const float distance = load<float>(record + kRecordDistance);
        if ((x > distance && (10.0f > distance || 20.0f > distance)) || kMaxPower > distance) {
            const float step = (x - load<float>(record + kRecordDistance)) / 3.0f;
            store<float>(record + kRecordTerm, load<float>(record + kRecordTerm) + step);
        }
    };
    const MatchContext ctx(context);

    const int32_t objectIndex = load<int16_t>(player + kPlayerObject);
    const uint32_t object = load<uint32_t>(ctx.object_array() + 4 * static_cast<uint32_t>(objectIndex));
    const uint8_t kind = load<uint8_t>(object + kObjectKind);

    if (kind == 27 || kind == 28 || kind == 50 || kind == 54) {
        if (load<uint8_t>(record + kRecordMode) == 10) {
            float x;
            uint32_t row;
            if (load<uint8_t>(object + kObjectKind) == 50) {
                x = load<float>(record + kRecordPowerA);
                if (52.0f > x) x = x * float_from_bits(0x3F333333);  // 0.7
                x = x * 20.0f / kPercent + 10.0f;
                row = kCurvesMode10 + 72;
            } else {
                constexpr float kMode10Max = 25.0f;
                x = load<float>(record + kRecordPowerA) * kMode10Max / kPercent;
                if (kMinPower > x) {
                    x = kMinPower;
                } else if (x > kMode10Max) {
                    x = kMode10Max;
                }
                row = 15.0f > x ? kCurvesMode10 : kCurvesMode10 + 36;
            }
            store<float>(record + kRecordTerm, line(row, x));
            return;
        }
        const float power = load<float>(record + kRecordPowerA);
        float x = power * kMaxPower / kPercent;
        if (32.0f > power && load<int16_t>(player + kPlayerObject) == 159) {
            const float powerB = load<float>(record + kRecordPowerB);
            store<uint8_t>(record + kRecordMode, 6);
            x = powerB * kMaxPower / kPercent;
        }
        x = clamp_power(x);
        const float slow = load<uint8_t>(object + kObjectKind) == 54 ? 20.0f : float_from_bits(0x412E6666);  // 10.9
        store<float>(record + kRecordTerm, line(slow > x ? kCurveLowPower : kCurveDefault, x));
        const uint8_t mode = load<uint8_t>(record + kRecordMode);
        if (mode == 1 || mode == 2) {
            store<float>(record + kRecordTerm, 10.0f);
            return;
        }
        close_in(x);
        return;
    }

    if (kind == 61) {
        const int16_t id = load<int16_t>(player + kPlayerObject);
        if (id == 901 || id == 902 || id == 903) {
            store<float>(record + kRecordTerm, -10.0f);
            return;
        }
        if (id != 286 && id != 897 && id != 898 && id != 899) return;
    } else if (kind == 62) {
        if (load<int16_t>(player + kPlayerObject) != 287) return;
    } else {
        store<float>(record + kRecordTerm, 0.0f);
        return;
    }
    const float x = clamp_power(load<float>(record + kRecordPowerB) * kMaxPower / kPercent);
    store<float>(record + kRecordTerm, line(kCurveDefault, x));
    close_in(x);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0F6358, player_kick_speed_by_object_kind, game::player::kick_speed_a)
VS2_GAME_FUNCTION(0x0C0F67C8, player_kick_angle_by_skill_and_power, game::player::kick_angle_b)
VS2_GAME_FUNCTION(0x0C0F6EF2, player_kick_curve_term_by_power, game::player::kick_term_c)
VS2_GAME_FUNCTION(0x0C0F72E8, player_kick_record_update, game::player::kick_record_update)
