// The per-frame update of a player's AI record (the sub-record at +628 of the player's slot record, run by
// player_refresh_slot_frame_update_pair with the owning player record): pair state, active entry and AI dispatch first, then the
// state change and its follow-up steps, the position shift and the height profile of the current action, and
// finally the hand-over to the next stage of the update (0C05D2BC) as a tail call.
#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"
#include "player/ai/functions.h"
#include "player/functions.h"
#include "player/motion/functions.h"

namespace vs2::game::player {
namespace {

// AI record.
constexpr uint32_t kRecordDescriptor = 0;  // word: descriptor of the current action
constexpr uint32_t kRecordLinked = 4;  // word: descriptor of the linked action
constexpr uint32_t kRecordHold = 42, kRecordForce = 43;  // signed bytes: 1 forces the state change
constexpr uint32_t kRecordHistory = 92;  // 16 bytes: copy of the shift block of the previous frame
constexpr uint32_t kRecordPaired = 112, kRecordActive = 113;  // signed bytes
constexpr uint32_t kRecordPeakHeight = 168;  // float: height reached at the action's peak
constexpr uint32_t kRecordLinkedFlag = 208;  // byte: 1 while the record follows its linked descriptor
constexpr uint32_t kRecordCountdown = 224;  // word: counts down to 0
constexpr uint32_t kRecordShift = 232;  // 16 bytes from here: the shift (dx, dz) and two more words
constexpr uint32_t kRecordShiftZ = 236;
constexpr int32_t kResetModeEntry = 2;

// Descriptor.
constexpr uint32_t kDescriptorKind = 24;  // byte
constexpr uint32_t kDescriptorFlags = 25;  // byte: bit 0 - the action has a height profile
constexpr uint32_t kDescriptorPeak = 116;  // float: action clock at the peak
constexpr uint32_t kDescriptorRiseStart = 152;  // float: action clock where the rise starts
constexpr uint32_t kDescriptorFallEnd = 156;  // float: action clock where the fall ends

// Owner (player) record.
constexpr uint32_t kOwnerFlags = 24;  // word: bit 8 forces the state change when the flag test holds
constexpr uint32_t kOwnerY = 1140;  // float: height
constexpr uint32_t kOwnerClock = 1184;  // float: position along the current action
constexpr uint32_t kOwnerTeam = 0xD00;  // word: team record
constexpr uint32_t kTeamAnimated = 480;  // word: non-zero runs the animation state update
constexpr uint32_t kTeamKind = 236;  // byte: kind of the descriptor the record follows, or 0

constexpr uint32_t kShiftBlockSize = 16;

}  // namespace

// player_frame_update
void frame_update(uint32_t record, uint32_t owner) {
    {
        GuestFrame frame(16);  // three saved registers and the return address
        const uint32_t team = load<uint32_t>(owner + kOwnerTeam);
        call::ai_refresh_pair_state(record, owner);
        call::ai_select_active_entry(record, owner);
        call::ai_player_attempt_dispatcher(record, owner);
        if (load<uint32_t>(team + kTeamAnimated) != 0) call::player_anim_state_update(owner);

        bool changeState = load<int8_t>(record + kRecordHold) == 1 || load<int8_t>(record + kRecordForce) == 1;
        if (!changeState && static_cast<int32_t>(call::player_test_flags_0x18(owner)) == 1) {
            changeState =
                load<uint8_t>(record + kRecordLinkedFlag) == 1 || ((load<uint32_t>(owner + kOwnerFlags) >> 8) & 1) == 1;
        }
        if (changeState) {
            call::player_record_state_change(record, owner);
            if (load<uint8_t>(record + kRecordLinkedFlag) == 1) {
                call::ai_refresh_from_entry(record, owner);
                call::player_reset_to_default(record, owner);
                call::ai_start_formation_step(record, owner);
                call::ai_reset_on_state_entry(record, owner, kResetModeEntry);
                call::ai_shot_ready_update(record, owner);
            } else {
                call::ai_start_formation_step(record, owner);
                call::ai_state_code_step(record, owner);
            }
        } else {
            call::ai_state_code_step(record, owner);
        }

        // A pending shift moves the player (NaN counts as non-zero, as in the original's compares).
        if (!(load<float>(record + kRecordShift) == 0.0f) || !(load<float>(record + kRecordShiftZ) == 0.0f)) {
            call::player_shift_position(owner, load<float>(record + kRecordShift),
                            load<float>(record + kRecordShiftZ));
        }

        // Height profile of actions that have one: linear from 0 at the rise start to the peak height at the peak,
        // back to 0 at the fall end; 0 before the rise start and after the fall end.
        if ((load<uint8_t>(load<uint32_t>(record + kRecordDescriptor) + kDescriptorFlags) & 1) == 1) {
            const auto descriptor_float = [&](uint32_t field) {
                return load<float>(load<uint32_t>(record + kRecordDescriptor) + field);
            };
            const float clock = load<float>(owner + kOwnerClock);
            if (!(descriptor_float(kDescriptorRiseStart) > clock) && !(clock > descriptor_float(kDescriptorPeak))) {
                const float riseStart = descriptor_float(kDescriptorRiseStart);
                const float elapsed = load<float>(owner + kOwnerClock) - riseStart;
                const float rising = load<float>(record + kRecordPeakHeight) * elapsed;
                store<float>(owner + kOwnerY, rising / (descriptor_float(kDescriptorPeak) - riseStart));
            } else {
                const float now = load<float>(owner + kOwnerClock);
                float height = 0.0f;
                if (now > descriptor_float(kDescriptorPeak) && !(now > descriptor_float(kDescriptorFallEnd))) {
                    const float fallEnd = descriptor_float(kDescriptorFallEnd);
                    const float falling = load<float>(record + kRecordPeakHeight) * (fallEnd - now);
                    height = falling / (fallEnd - descriptor_float(kDescriptorPeak));
                }
                store<float>(owner + kOwnerY, height);
            }
        }

        uint8_t kind = 0;
        bool followsDescriptor = false;
        uint32_t descriptor = 0;
        if (load<int8_t>(record + kRecordPaired) == 1 && load<uint8_t>(record + kRecordLinkedFlag) == 1) {
            descriptor = load<uint32_t>(record + kRecordLinked);
            followsDescriptor = true;
        } else if (load<int8_t>(record + kRecordActive) == 1) {
            descriptor = load<uint32_t>(record + kRecordDescriptor);
            followsDescriptor = true;
        }
        if (followsDescriptor) kind = load<uint8_t>(descriptor + kDescriptorKind);
        store<uint8_t>(team + kTeamKind, kind);  // the team record as read on entry

        copy_struct_words(record + kRecordHistory, record + kRecordShift, kShiftBlockSize);
        if (load<uint32_t>(record + kRecordCountdown) != 0) {
            store<uint32_t>(record + kRecordCountdown, load<uint32_t>(record + kRecordCountdown) - 1);
        }
    }
    call::player_anim_state_dispatch.tail(record, owner);
}

}  // namespace vs2::game::player

VS2_GAME_FUNCTION(0x0C0696AC, player_frame_update, game::player::frame_update)
