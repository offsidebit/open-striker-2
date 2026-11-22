// A selection screen built on the ring of item models (hud_draw_model_ring): one frame of input and drawing. The
// side's controller turns the ring by one position with the buttons at bit 6 and bit 7 of its 16 input bits (a press,
// or a hold on every 8th frame through the shared auto-repeat counter) and confirms with button 4, which fades the
// screen out.
#include <cstdint>

#include "abi.h"
#include "guest.h"
#include "libc/runtime.h"

namespace vs2::game::competition {
namespace {

constexpr uint32_t kSideControllerClass = 0x0C085CD8;  // side_controller_class(side)
constexpr uint32_t kSetOffset = 0x0C114C2C;            // gfx_set_offset_vec3(x, y, z)
constexpr uint32_t kSetFov = 0x0C11476A;               // camera_set_fov(angle)
constexpr uint32_t kMarkerFirstPair = 0x0C08C760;      // hud_marker_first_pair()
constexpr uint32_t kCameraLookAt = 0x0C076E9C;         // gfx_camera_look_at_obj_save(camera)
constexpr uint32_t kButtonFree = 0x0C1157E0;           // input_button_4_free(side)
constexpr uint32_t kPlaySound = 0x0C11603E;            // snd_play_se_command_2(sound)
constexpr uint32_t kDrawModelRing = 0x0C084B8C;        // hud_draw_model_ring(ring)
constexpr uint32_t kDrawSpriteAlpha = 0x0C0ECE54;      // hud_draw_sprite_alpha(asset, x, y, sx, sy, z, alpha)

constexpr uint32_t kModeRecordPointer = 0x0C2DA628;    // word: mode record; s8 +2 above 1 hands the screen to side 2
constexpr uint32_t kRepeatCounter = 0x0C345FA4;        // s8: frames a direction has been held

// Match context.
constexpr uint32_t kContextMatch = 12;                 // word: match record; its s8 +10 is the side
constexpr uint32_t kMatchSide = 10;
constexpr uint32_t kContextCamera = 28;                // word: camera record
constexpr uint32_t kContextHeld = 60;                  // word: buttons held, 16 bits per port
constexpr uint32_t kContextPressed = 68;               // word: buttons pressed this frame

// Ring record (the argument), as hud_draw_model_ring reads it.
constexpr uint32_t kRingFront = 0;                     // s8: the position of the item in front
constexpr uint32_t kRingSpins = 2;                     // s16 per position: the item's own spin
constexpr uint32_t kRingTurn = 22;                     // s8: turn offset, in 1/30 of a position
constexpr uint32_t kRingEarlierTurns = 23;             // s8 x 7: turn offsets of earlier frames
constexpr uint32_t kRingCount = 30;                    // s8: number of items
constexpr uint32_t kRingFade = 41;                     // s8: frames of the closing fade, 0 while selecting

// Camera record fields written before the look-at.
constexpr uint32_t kCameraPosition = 0, kCameraTarget = 24;
constexpr float kCameraY = 0x1.47ae14p+0f;             // 1.28 (0x3FA3D70A)
constexpr float kCameraZ = 0x1.ca3d70p+2f;             // 7.16 (0x40E51EB8)
constexpr float kTargetY = -0x1.8f5c28p+0f;            // -1.56 (0xBFC7AE14)
constexpr uint32_t kFov = 10240;

constexpr int32_t kSharedSide = 2;                     // both ports
constexpr uint32_t kDirectionsPort0 = 240;             // bits 4..7 of port 0 ...
constexpr uint32_t kDirectionsPort1 = 0x00780000;      // ... and, times bit 1 of the port set, of port 1
constexpr int32_t kRepeatStart = 8, kRepeatPeriod = 8, kRepeatFire = 15;
constexpr uint32_t kSoundConfirmA = 286, kSoundConfirmB = 285, kSoundTurn = 293;
constexpr int8_t kTurnSteps = 30;

constexpr uint32_t kFadeSprite = 17856;
constexpr float kFadeOrigin = -8.0f;
constexpr float kFadeWidth = 82.0f, kFadeHeight = 62.0f;
constexpr float kFadeDepth = 0x1.003ee8p-9f;           // 0.00195499975 (0x3B001F74)
constexpr float kFadeFrames = 20.0f;
constexpr int32_t kFadeLastFrame = 20;

// r8..r13, fr15, pr and macl.
constexpr uint32_t kFrameBytes = 36;

int32_t ring_byte(uint32_t ring, uint32_t offset) { return load<int8_t>(ring + offset); }

// The direction bits of the port set (1 = port 0, 2 = port 1, 3 = both).
uint32_t direction_mask(uint32_t ports) { return (ports & 1) * kDirectionsPort0 | (ports & 2) * kDirectionsPort1; }

// A button at `bit` of each port in the set: port 0 at `bit`, port 1 at `bit` + 16.
uint32_t button_mask(uint32_t ports, uint32_t bit) { return (ports & 2) << (bit + 15) | (ports & 1) << bit; }

// Turns the ring one position: the new front item, and the turn offset of this and the earlier frames set to a
// whole position the other way, so that the ring turns smoothly into place.
void turn_ring(uint32_t ring, int32_t newFront, int8_t turn) {
    store<uint8_t>(ring + kRingFront, static_cast<uint8_t>(newFront));
    store<int8_t>(ring + kRingTurn, turn);
    for (uint32_t p = ring + kRingEarlierTurns; p < ring + kRingCount; ++p) store<int8_t>(p, turn);
    call_game<void>(kPlaySound, kSoundTurn);
}

// Whether the move button at `mask` acts this frame: pressed with the repeat counter at 0, or held with it at 15.
bool move_requested(uint32_t context, uint32_t mask) {
    if ((load<uint32_t>(context + kContextPressed) & mask) != 0 && load<int8_t>(kRepeatCounter) == 0) return true;
    return (load<uint32_t>(context + kContextHeld) & mask) != 0 && load<int8_t>(kRepeatCounter) == kRepeatFire;
}

}  // namespace

// model_ring_select_step @0C085090(ring): returns 1 when the closing fade has passed frame 20, else 0.
// The side is the match record's side byte, or 2 (both ports) when the mode record's byte +2 is above 1. The repeat
// counter counts the frames a direction is held, restarts at 0 on a press and runs 8..15 cyclically after 8 frames.
// While the ring is turning (turn offset non-zero) the offset moves one step towards 0; otherwise the front item's
// spin counts up and, unless the fade has started, button 4 starts it (two sounds) or bit 6 / bit 7 turn the ring
// back / forward. The turn offset is then pushed into the history of earlier offsets (the original writes it to the
// first entry before shifting, so the first two entries end up equal), the ring drawn and the fade drawn.
int32_t model_ring_select_step(uint32_t ring, ContextPointer context) {
    const GuestFrame frame(kFrameBytes);
    const uint32_t ctx = context.address;
    int32_t side = load<int8_t>(load<uint32_t>(ctx + kContextMatch) + kMatchSide);
    if (load<int8_t>(load<uint32_t>(kModeRecordPointer) + 2) > 1) side = kSharedSide;
    call_game<void>(kSideControllerClass, static_cast<uint32_t>(side));
    const uint32_t ports = static_cast<uint32_t>(side + 1);

    if ((load<uint32_t>(ctx + kContextHeld) & direction_mask(ports)) != 0) {
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>(load<int8_t>(kRepeatCounter) + 1));
    } else {
        store<uint8_t>(kRepeatCounter, 0);
    }
    if ((load<uint32_t>(ctx + kContextPressed) & direction_mask(ports)) != 0) store<uint8_t>(kRepeatCounter, 0);
    const int32_t held = load<int8_t>(kRepeatCounter);
    if (held > kRepeatStart) {
        store<uint8_t>(kRepeatCounter, static_cast<uint8_t>((held - kRepeatStart) % kRepeatPeriod + kRepeatStart));
    }

    call_game<void>(kSetOffset, 0.0f, 0.0f, 1.0f);
    call_game<void>(kSetFov, kFov);
    call_game<void>(kMarkerFirstPair);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraPosition, 0.0f);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraPosition + 4, kCameraY);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraPosition + 8, kCameraZ);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraTarget, 0.0f);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraTarget + 4, kTargetY);
    store<float>(load<uint32_t>(ctx + kContextCamera) + kCameraTarget + 8, 0.0f);
    call_game<void>(kCameraLookAt, load<uint32_t>(ctx + kContextCamera));

    if (ring_byte(ring, kRingTurn) != 0) {
        const int32_t turn = ring_byte(ring, kRingTurn);
        store<uint8_t>(ring + kRingTurn, static_cast<uint8_t>(turn >= 0 ? ring_byte(ring, kRingTurn) - 1
                                                                        : ring_byte(ring, kRingTurn) + 1));
    } else {
        const uint32_t spin = ring + kRingSpins + 2 * static_cast<uint32_t>(ring_byte(ring, kRingFront));
        store<uint16_t>(spin, static_cast<uint16_t>(load<int16_t>(spin) + 1));
        if (ring_byte(ring, kRingFade) == 0) {
            if (call_game<int32_t>(kButtonFree, static_cast<uint32_t>(side)) != 0) {
                call_game<void>(kPlaySound, kSoundConfirmA);
                call_game<void>(kPlaySound, kSoundConfirmB);
                store<uint8_t>(ring + kRingFade, 1);
            } else if (move_requested(ctx, button_mask(ports, 6))) {
                const int32_t count = ring_byte(ring, kRingCount);
                turn_ring(ring, game_mod(ring_byte(ring, kRingFront) + count - 1, count), -kTurnSteps);
            } else if (move_requested(ctx, button_mask(ports, 7))) {
                const int32_t front = ring_byte(ring, kRingFront) + 1;
                turn_ring(ring, game_mod(front, ring_byte(ring, kRingCount)), kTurnSteps);
            }
        }
    }

    store<int8_t>(ring + kRingEarlierTurns, load<int8_t>(ring + kRingTurn));
    for (uint32_t p = ring + kRingEarlierTurns + 6; p > ring + kRingEarlierTurns; --p) {
        store<int8_t>(p, load<int8_t>(p - 1));
    }
    call_game<void>(kDrawModelRing, ring);

    if (!(ring_byte(ring, kRingFade) > 0)) return 0;
    const float alpha = static_cast<float>(ring_byte(ring, kRingFade)) / kFadeFrames;
    call_game<void>(kDrawSpriteAlpha, kFadeSprite, kFadeOrigin, kFadeOrigin, kFadeWidth, kFadeHeight, kFadeDepth,
                    alpha);
    const int32_t fade = ring_byte(ring, kRingFade);
    store<uint8_t>(ring + kRingFade, static_cast<uint8_t>(fade + 1));
    return fade > kFadeLastFrame ? 1 : 0;
}

}  // namespace vs2::game::competition

VS2_GAME_FUNCTION(0x0C085090, model_ring_select_step, game::competition::model_ring_select_step)