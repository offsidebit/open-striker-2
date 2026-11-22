// Target selection for the team's player slots. Each slot record (one word per slot at context +76) holds a current
// target (+776), an alternative (+812), a forced target (+816, -2 = none) and a preferred player (+4); player
// numbers index the context's player table (+196). The output record receives the chosen target per slot.
// The match context (r14) is a ContextPointer with fields named by offset; meanings are partly guessed.
#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr int32_t kNone = -2;

constexpr uint32_t kContextWorld = 4;     // word: world record
constexpr uint32_t kContextBall = 20;     // word: record with the ball holder byte (+127) and position (+88)
constexpr uint32_t kContextRules = 24;    // word: record whose byte +10 relaxes the preferred-player rule
constexpr uint32_t kContextSlots = 76;    // one word per slot
constexpr uint32_t kContextPlayers = 196;  // one word per player

constexpr uint32_t kWorldOwner = 14516;      // word: slot that owns the current action
constexpr uint32_t kWorldAction = 15496;     // word: address of the current action code
constexpr uint32_t kWorldLastTarget = 14504;  // word: target used by code 24
constexpr int32_t kBlockingAction = 66;

constexpr uint32_t kBallHolder = 127;  // s8 in the ball record: holder, -2 = none
constexpr uint32_t kBallPosition = 88;  // floats x, z (+88, +92); s8 at +126: side
constexpr uint32_t kBallSide = 38;      // relative to the position

class Slot : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    int32_t preferred() const { return load<int32_t>(at(4)); }      // +4
    int32_t current() const { return load<int32_t>(at(776)); }      // +776
    int32_t alternative() const { return load<int32_t>(at(812)); }  // +812
    int32_t forced() const { return load<int32_t>(at(816)); }       // +816, kNone when not forced
};

constexpr uint32_t kOutChosen = 204;   // word in the output record: last chosen target
constexpr uint32_t kOutTargets = 8;    // word per slot: chosen target
constexpr uint32_t kOutPreferred = 16;  // word per slot: preferred player confirmed

constexpr uint32_t kResolveTarget = 0x0C0E41D4;  // player_pick_pair_best(target, fallback)
constexpr uint32_t kFindNearest = 0x0C0E1B1A;    // team_find_nearest_excl1(slot, side, 0, x, z)
constexpr uint32_t kRoleCheck = 0x0C0E4B7C;      // player_role_check_0x11(player)
constexpr uint32_t kPickPreferred = 0x0C0E40D4;  // player_pick_preferred(target, preferred)

uint32_t player_of(ContextPointer context, int32_t number) {
    return load<uint32_t>(context.address + kContextPlayers + 4 * number);
}

}  // namespace

// ai_choose_slot_target @0C096AA2: chooses the target of a slot for the given action code (23..27 have their own rules).
// Returns 1 when a target was stored in the output's per-slot table, 0 otherwise.
int32_t choose_slot_target(uint32_t out, uint32_t slotIndex, int32_t code, ContextPointer context) {
    GuestFrame frame(36);  // six saved registers, the return address and two local words
    const Slot slot(load<uint32_t>(context.address + kContextSlots + 4 * slotIndex));
    const uint32_t world = load<uint32_t>(context.address + kContextWorld);
    const int32_t current = slot.current();
    const int32_t alternative = slot.alternative();
    const int32_t preferred = slot.preferred();
    if (load<uint32_t>(world + kWorldOwner) == slotIndex &&
        load<int32_t>(load<uint32_t>(world + kWorldAction)) == kBlockingAction) {
        return 0;
    }

    if (code == 25 || code == 27 || code == 26) {
        store<int32_t>(out + kOutChosen, slot.forced() != kNone ? slot.forced() : current);
    }
    int32_t target = code;
    if (slot.forced() != kNone) {
        if (slot.forced() == current) return 0;
        target = slot.forced();
    }

    const uint32_t ball = load<uint32_t>(context.address + kContextBall);
    if (target == 24) {
        target = load<int32_t>(load<uint32_t>(context.address + kContextWorld) + kWorldLastTarget);
    } else if (target == 23) {
        target = call_game<int32_t>(kResolveTarget, current, alternative) == alternative ? alternative : kNone;
    } else if (target == 25) {
        target = load<int8_t>(ball + kBallHolder);
        store<int32_t>(out + kOutChosen, target);
    } else if (target == 27 || target == 26) {
        int32_t holder;
        if (load<int8_t>(ball + kBallHolder) == kNone) {
            const uint32_t position = ball + kBallPosition;
            const int32_t side = load<int8_t>(position + kBallSide);
            holder = call_game<int32_t>(kFindNearest, slotIndex, side, 0, load<float>(position),
                                        load<float>(position + 4));
        } else {
            holder = load<int8_t>(ball + kBallHolder);
        }
        target = call_game<int32_t>(kResolveTarget, holder, slot.alternative());
        store<int32_t>(out + kOutChosen, target);
    }

    if (target == current) {
        if (alternative == current) {
            target = kNone;
        } else {
            target = call_game<int32_t>(kRoleCheck, player_of(context, slot.current())) == 1 ? alternative : kNone;
        }
    }
    if (target != kNone && call_game<int32_t>(kRoleCheck, player_of(context, target)) == 1) target = kNone;

    if (target == kNone) {
        if (call_game<int32_t>(kPickPreferred, current, preferred) == preferred) {
            store<int32_t>(out + kOutPreferred + 4 * slotIndex, preferred);
        }
        return 0;
    }
    if (load<int8_t>(load<uint32_t>(context.address + kContextRules) + 10) == 0 && target == preferred) {
        store<int32_t>(out + kOutPreferred + 4 * slotIndex, target);
        if (current == alternative) return 0;
        target = alternative;
    }
    store<int32_t>(out + kOutTargets + 4 * slotIndex, target);
    return 1;
}

// Group flags: every slot record also describes a range of players (+8 first, +44 last, inclusive); each player's
// sub-record (+3328) has a flag byte at +675.
namespace {

constexpr uint32_t kGroupFirst = 8;    // word in a slot record: first player number
constexpr uint32_t kGroupLast = 44;    // word: last player number (inclusive)
constexpr uint32_t kPlayerSub = 3328;  // word in a player: its sub-record
constexpr uint32_t kSubFlag = 675;     // byte in the sub-record
constexpr uint32_t kSubState = 180;    // word in the sub-record: bits 0x0C force the flag
constexpr uint32_t kSubSpeed = 148;    // float in the sub-record
constexpr uint32_t kPlayerX = 1136;    // floats in a player record
constexpr uint32_t kPlayerZ = 1144;
constexpr uint32_t kPlayerHandle = 44;  // word in a player record

constexpr uint32_t kContextMatch = 52;  // word: match record; its s16 at +16 is the match mode
constexpr uint32_t kRequestOwnGroup = 28;    // word in the request: slot whose group is cleared
constexpr uint32_t kRequestOtherGroup = 36;  // word: slot whose group is evaluated
constexpr uint32_t kRequestReference = 80;   // word: reference player number

constexpr uint32_t kInRange = 0x0C1099AA;     // math_point_in_view_band(handle, x, z, refX, refZ, 0, 10, 5)
constexpr uint32_t kField78Active = 0x0C0E52C2;  // player_get_field78_active(sub-record)

uint32_t slot_record(ContextPointer context, uint32_t byteOffset) {
    return load<uint32_t>(context.address + kContextSlots + byteOffset);
}

// The group's last player is re-read after every player, as the original does.
void clear_group_flags(uint32_t group, ContextPointer context) {
    for (int32_t number = load<int32_t>(group + kGroupFirst); number <= load<int32_t>(group + kGroupLast); ++number) {
        store<uint8_t>(load<uint32_t>(player_of(context, number) + kPlayerSub) + kSubFlag, 0);
    }
}

}  // namespace

// ai_update_group_flags @0C096D30: in match mode 6 clears the flag of every player of the first two slots' groups. Otherwise
// it clears the flags of the request's own group and sets the flag of each player of the other group that is in a
// forced state, is not faster than 11.2 and within range of the reference player, or whose field-78 code is 8 or 10.
void update_group_flags(uint32_t request, ContextPointer context) {
    constexpr int16_t kModeAllClear = 6;
    constexpr uint32_t kFirstTwoSlotsBytes = 8;
    constexpr uint32_t kForcedBits = 12;
    constexpr float kSpeedLimit = 0x1.666666p+3f;  // game value 11.2 (0x41333333)
    constexpr float kRangeArg0 = 0.0f, kRangeArg1 = 10.0f, kRangeArg2 = 5.0f;
    constexpr uint8_t kCodeA = 10, kCodeB = 8;

    GuestFrame frame(32);  // six saved registers, one float register and the return address
    if (load<int16_t>(load<uint32_t>(context.address + kContextMatch) + 16) == kModeAllClear) {
        for (uint32_t offset = 0; offset < kFirstTwoSlotsBytes; offset += 4) {
            clear_group_flags(slot_record(context, offset), context);
        }
        return;
    }
    clear_group_flags(slot_record(context, 4 * load<uint32_t>(request + kRequestOwnGroup)), context);

    const uint32_t group = slot_record(context, 4 * load<uint32_t>(request + kRequestOtherGroup));
    const uint32_t reference = player_of(context, load<int32_t>(request + kRequestReference));
    for (int32_t number = load<int32_t>(group + kGroupFirst); number <= load<int32_t>(group + kGroupLast); ++number) {
        const uint32_t player = player_of(context, number);
        const uint32_t sub = load<uint32_t>(player + kPlayerSub);
        bool flagged = (load<uint32_t>(sub + kSubState) & kForcedBits) != 0;
        if (!flagged && !(load<float>(sub + kSubSpeed) > kSpeedLimit)) {
            const uint32_t handle = load<uint32_t>(reference + kPlayerHandle);
            flagged = call_game<int32_t>(kInRange, handle, load<float>(player + kPlayerX),
                                         load<float>(player + kPlayerZ), load<float>(reference + kPlayerX),
                                         load<float>(reference + kPlayerZ),
                                         kRangeArg0, kRangeArg1, kRangeArg2) != 0;
        }
        if (!flagged) {
            const uint8_t code = static_cast<uint8_t>(call_game<uint32_t>(kField78Active, sub));
            flagged = code == kCodeA || code == kCodeB;
        }
        store<uint8_t>(sub + kSubFlag, flagged ? 1 : 0);
    }
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C096AA2, ai_choose_slot_target, game::player::choose_slot_target)
VS2_GAME_FUNCTION(0x0C096D30, ai_update_group_flags, game::player::update_group_flags)
