// A team AI record's "situation code" (byte +11, 0..6), chosen from the world record's current action. The
// meaning of the codes and of most world fields is not established; they are named by offset.
// The match context (r14) is a ContextPointer: +4 the world record, +8 a record whose word +204 is a team number.
#include <cmath>

#include "abi.h"
#include "guest.h"

namespace vs2::game::player {
namespace {

constexpr uint32_t kContextWorld = 4;
constexpr uint32_t kContextTeams = 8;
constexpr uint32_t kTeamsActive = 204;  // word: number of the active team

constexpr uint32_t kWorldFlags = 20;         // word: low nibble 15 selects code 6
constexpr uint32_t kWorldOwner = 14516;      // word: player number that owns the action
constexpr uint32_t kWorldShot = 14712;       // word: -2 when there is no shot
constexpr uint32_t kWorldShotTime = 14716;   // word: shot timer (its low halfword is copied; low 9 bits index)
constexpr uint32_t kWorldShotOffset = 14728;  // float
constexpr uint32_t kWorldPass = 14736;       // word: pass timer, positive while a pass runs
constexpr uint32_t kWorldSamples = 152;      // 28-byte samples, indexed by a timer's low 9 bits
constexpr uint32_t kSampleSize = 28;
constexpr uint32_t kSampleIndexMask = 511;
constexpr uint32_t kSampleSpeed = 20;        // float in a sample

class TeamAi : public GuestRecord {
public:
    using GuestRecord::GuestRecord;
    uint32_t team() const { return load<uint32_t>(at(0)); }  // +0: team record (s8 +12 number, +14/+15 players)
    void set_code(uint8_t code) const { store<uint8_t>(at(11), code); }  // +11
    uint8_t count() const { return load<uint8_t>(at(12)); }              // +12
    void set_timer(int16_t value) const { store<int16_t>(at(152), value); }  // +152
    uint16_t timer() const { return load<uint16_t>(at(152)); }
    uint32_t pending() const { return load<uint32_t>(at(76)); }          // +76: cleared when the action changes
    void clear_pending() const { store<uint32_t>(at(76), 0); }
};

constexpr uint32_t kTeamNumber = 12;   // s8 in the team record
constexpr uint32_t kTeamFirst = 14;    // s8: first player
constexpr uint32_t kTeamSecond = 15;   // s8: second player
constexpr int32_t kNoPlayer = -2;

constexpr uint32_t kAlerts = 0x0C2CB0D0;  // one word per player number

constexpr uint32_t kFindPlayer = 0x0C09DF30;  // ai_active_slot_index(number): -2 when not found

uint32_t world(ContextPointer context) { return load<uint32_t>(context.address + kContextWorld); }

// When the team's second player owns the action, the indexed sample is fast and the timer is above 58, raise the
// alert of the team's first player.
void check_alert(const TeamAi& ai, uint32_t team, uint32_t timerOffset, ContextPointer context) {
    constexpr float kFastSample = 0x1.371c70p+4f;  // game value 19.4444427 (0x419B8E38)
    constexpr int32_t kAlertTime = 58;
    const uint32_t w = world(context);
    if (load<uint32_t>(w + kWorldOwner) != static_cast<uint32_t>(load<int8_t>(team + kTeamSecond))) return;
    const uint32_t sample = w + kWorldSamples + (load<uint32_t>(w + timerOffset) & kSampleIndexMask) * kSampleSize;
    if (!(load<float>(sample + kSampleSpeed) > kFastSample)) return;
    if (!(static_cast<int32_t>(ai.timer()) > kAlertTime)) return;
    store<uint32_t>(kAlerts + 4 * load<int8_t>(team + kTeamFirst), 1);
}

void choose_code(const TeamAi& ai, uint32_t team, ContextPointer context) {
    constexpr float kFarOffset = 34.0f;
    constexpr float kNearOffset = 0x1.6a3d70p+2f;  // game value 5.65999985 (0x40B51EB8)
    if (load<uint32_t>(load<uint32_t>(context.address + kContextTeams) + kTeamsActive) ==
        static_cast<uint32_t>(load<int8_t>(team + kTeamNumber))) {
        ai.set_code(1);
        return;
    }
    if (call_game<int32_t>(kFindPlayer, static_cast<int32_t>(load<int8_t>(team + kTeamFirst))) != kNoPlayer ||
        call_game<int32_t>(kFindPlayer, static_cast<int32_t>(load<int8_t>(team + kTeamSecond))) != kNoPlayer) {
        ai.set_code(3);
        return;
    }
    if (load<int32_t>(world(context) + kWorldPass) > 0) {
        ai.set_timer(load<int16_t>(world(context) + kWorldPass));
        ai.set_code(2);
        check_alert(ai, team, kWorldPass, context);
        return;
    }
    if (load<int32_t>(world(context) + kWorldShot) == kNoPlayer) {
        ai.set_code((load<uint32_t>(world(context) + kWorldFlags) & 0xF) == 15 ? 6 : 0);
        return;
    }
    ai.set_timer(load<int16_t>(world(context) + kWorldShotTime));
    const float offset = std::fabs(load<float>(world(context) + kWorldShotOffset));
    if (!(kFarOffset > offset)) {
        ai.set_code(static_cast<int32_t>(ai.count()) > 0 ? 5 : 6);
        return;
    }
    ai.set_code(kNearOffset > offset ? 2 : 4);
    check_alert(ai, team, kWorldShotTime, context);
}

}  // namespace

// ai_update_situation_code @0C09D400: sets the situation code: 1 when this team is the active one, 3 when one of its two
// players is found, 2 during a pass, otherwise from the shot state (0/6 without a shot, 2/4/5/6 by the shot's
// offset); during a pass or a near shot it may raise an alert. Finally the pending word is dropped unless the action
// still belongs to the team's first player or the world's first byte is 1.
void update_situation_code(uint32_t address, ContextPointer context) {
    GuestFrame frame(16);  // two saved registers, the return address and MACL
    const TeamAi ai(address);
    const uint32_t team = ai.team();
    choose_code(ai, team, context);
    if (ai.pending() == 0) return;
    if (load<uint32_t>(world(context) + kWorldOwner) != static_cast<uint32_t>(load<int8_t>(team + kTeamFirst)) &&
        load<int8_t>(world(context)) == 1) {
        return;
    }
    ai.clear_pending();
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C09D400, ai_update_situation_code, game::player::update_situation_code)
