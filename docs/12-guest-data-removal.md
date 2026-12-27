# Removing the guest memory

State (2026-12-23): `gen/` no longer holds code. Everything that runs is C++ in `src/`; a function without a rewrite
stops the game (only `vs2-check` can run the original), and no recorded session reaches one. What is left of
the console is its **data**: the game's state still lives in 16 MB of guest RAM, at the original's addresses and in its
layouts. Native functions call each other by name (`functions.h`), but arguments still pass through the SH-4's
registers as well.

## What ties the native code to the console

| area            | guest loads/stores (`load<`/`store<`) | notes |
|-----------------|--------------------------------------:|-------|
| game/player     | 16,879 | |
| game/match      |  5,491 | |
| game/gfx        |  4,042 | |
| game/hud        |  1,819 | |
| game/save       |  1,463 | |
| game/engine     |  1,363 | |
| other game/*    |  3,564 | camera, competition, input, libc, math, sdk, sound, stadium |
| **total**       | **34,621** in 1,223 files (133k lines) | plus 1,196 calls by address (`call_game`) |

`src/render`, `src/port`, `src/hw` and `src/platform` have no guest loads/stores.

## Order that removes layers without a flag day

1. Pick one subsystem whose data is self-contained and give its records C++ structures. While other code still reaches a
   record by address, the structure lies over game memory; once nothing does, it moves to a host object.
2. Gate-identical per subsystem; delete the bridge when no generated function reads that record.
3. `call_game` bridges disappear as their callee subsystem is converted (1,196 left, `tools/calls_check.py` counts them).
4. When no live code reads guest RAM: delete `Sh4Ctx`, `rc_call`, then the TA byte path and the timing model.

A/B every step (`tools/bench.sh ab`), oracle and gate identical; keep a step only if it is not slower.

## The game's stack (2026-12-23)

`GuestFrame` objects that only kept the stack as deep as the original's are gone (1,188 of 2,189); the rest hold locals
whose address goes to other functions, or that were simply written that way. To turn a frame into C++ variables one has
to know whether something reads a word of it that was never written. Test: a build whose `GuestFrame` fills its words
with garbage. Both gates and nine of ten 25,000-frame sessions do not notice; the tenth (seed 1) differs in 175 frames
from render 6304 on.

The reader is the action word of `select_and_run_action` (player/ai/option_search.cpp, frame offset 120).
`ai_pipeline_resolve_action_word` fills such a word field by field: index, mode, side. For the action indices 196 and
201 (the partner passes) it writes the index and the side but not the mode, so those five bits are whatever an earlier
call left on the stack, and the apply step then uses them as the candidate's mode. That is a defect of the original game.
Filling one word of an earlier frame at the same address (`attempt_general_action`, `try_partner_action`) is enough to
change the session.

Test: with the mode copied from the candidate in that branch, three 25,000-frame sessions (seeds 1, 51, 77) are
identical with and without garbage in every frame. Compared with today's behaviour, seed 1 changes in the same number of
frames, 175. So when that frame becomes C++ variables the mode needs a defined value, and copying the candidate's, as the
other branches do, is the natural one; it is a deliberate change of behaviour, to be committed on its own.

`ai_refresh_intercept` (player/ai/intercept_state.cpp) also copies words nobody wrote: a point-mode entry that is kept
although `ai_point_target_test` failed takes over an unfilled candidate. Garbage there has not changed any frame so far.

## Checker findings on new seeds (2026-12-13)

Seeds 12, 16 and 17 (20,001 frames, 64 calls per function compared) found:
- `ai_code_allowed` (0C05C99E): the kind table at context +56 is a pointer, not an inline table; the rewrite read the
  wrong kind record (sometimes address 0x11). Fixed; seed 12 now has 0 mismatches.
- `hud_draw_pad_status` / `_thunk` (0C10E17E, 0C10F58E): differences in the locals of the parent's frame, which these
  pieces release on exit. They run only when the generated original of `hud_options_rows_draw` runs (under the
  checker); the game runs the native loop. Closed as a checker artifact (seed 61): every differing byte lies in
  [entry sp, entry sp + 76), the parent's frame, and both versions leave with sp = entry sp + 80, so after the
  return those bytes are dead stack. The checker exempts only the 64 KB below the entry sp, which assumes a function
  never pops its caller's frame; these two pieces do. The bytes are not only the loop state: the row body uses the
  frame as scratch for every row kind (+15, +16, +23, +24, +31, +36, +44, +48, +52..+71, ...), and which of them
  hold what at exit depends on the kinds of all rows drawn. Writing back +48 and +60 alone would only clear the
  `_thunk` reports, whose single differing byte is the row word +48 (8 of 72 on seed 61, 120,001 frames: 64 of
  64 checked calls of the row body and 8 of 64 of the loop test differ, all inside the frame); matching them all
  would mean replaying every scratch store of the row body, for bytes that nothing reads: the
  native start (0C10E144) writes none of them either and passes, and the two pieces are reached only from the
  generated start and from each other. A checker that anchored the dead window at max(entry sp, exit sp) would
  pass them.
- `save_draw_slot_panel` (0C1112D8), seed 61: the width bytes of two sprite rectangles were read 4 bytes too far
  (the original's offsets 22354 and 21850 already include the width byte's +4). The info lines and the edit frame
  were drawn too wide or too far right (the TA vertex buffer at 0CECDExx differed). Fixed; 0 mismatches.

## Model meshes (2026-12-24)

`src/game/gfx/native_mesh.cpp` makes a copy of every mesh the first time it is drawn: its vertices, each one once and
grouped by four for the transform, and its triangles. The model drawer transforms and lights the vertices straight
into the frame (`ModelDrawer::transform_mesh`) and hands over triangles, both for lists that go to the TA as they are
built and for those built in RAM. The disc's vertex records are read once; the TA's vertex parameters are not made.

The copy has to follow the game's memory. A variant that logged every write to a mesh found who writes to them in
80,000 frames of four sessions, and reading the code found two more: disc reads and asset binding, the scrolling
boards (`scrolling_boards.cpp`, `board_model.cpp`), the goal net (`goal_net.cpp`, `anim_slots.cpp`) and the vertex sets
of `table_helpers.cpp`. Each of them calls `native_meshes_written` or `native_meshes_loaded`. As a safety net a mesh is
also compared with the game's memory every 32 to 63 uses, and one that is caught changing without notice is compared
every time from then on. `VS2_MESH_CHECK=1` compares every time and prints such changes: run it after touching any
code that writes to models.

Still on the old path: blocks that cross the near plane (clipped vertex by vertex), meshes with a colour in every
vertex, meshes in RAM lists that go on with the face colours of the mesh before, and the bump-mapped ones.

## Stack frames that never leave their function (2026-12-24)

360 of the 914 remaining `GuestFrame` objects were only used by the function that made them. A script turned them into
C++ variables: words the original stored and never read are gone, a stored parameter is the parameter again, the rest got
names from what is stored in them. Left are the frames whose address goes to another function (528) and a few whose
words are read with different widths (10), through a computed offset (9) or without having been written (6).

## The direction routine (2026-12-24)

The original reaches `math_atan2_fixed` through the first word of the match context, which the main loop sets once and
nothing changes. 188 places called whatever address that word held, with the arguments in the SH-4's registers; they
now call `call::math_atan2_fixed`. 248 lines with a call by address
are left; most pick their function from a table or from a record's callback.

## Results through references (2026-12-24)

131 parameters of 82 functions were the address of one value to fill in (`math_polar_offset16(angle, outX, outZ, ...)`).
They are C++ references now. `abi.h` keeps the original's convention around them: called by address, such a function
gets a copy of the value there and the copy goes back when it returns; a `GameFunction` that has to go through its
address lends a C++ variable room on the game's stack. A caller whose value really is in guest memory writes
`guest_ref<float>(address)`. With that, 172 more stack frames became variables; 382 are left, most of them structures
(action words, lists, text) that several functions read.

On 2026-12-24 the camera projection, the player step chain and the match-position getter got `float&` / `int8_t&`
outputs, and 14 more frames turned out to be plain variables: 354 were left. The ones that read words they never wrote
(texture_reload, rank_tables, group_table, pitch_bounds, kick_heading, pair_probe_heading) have to stay until the
value they really want is known.

Later that day whole structures could be passed the same way: `PointXZ&` (a point on the pitch), `SpriteInfo&` (what
the sprite routines read about an image), `TeamCell&` (who plays a team of a match, and its code), `PlayerNumbers&`.
`abi::load_value` / `store_value` copy them word by word (half-words for a structure of 2 bytes) when the other side
wants an address. With them, and with the pairing, marking, event and menu routines written with variables, 291
frames are left.

Then the action words of the players became `ActionWord` and the pair that picks them `ActionChoice`
(player/action_word.h), passed by reference through the whole action pipeline: 264 frames are left.

Then the drawing library: lines, list set-up, palettes, backgrounds, video modes, texture banks, the small screen's
pictures and the texture attributes of models work on C++ structures and arrays, 60 frames less: 203 are left. The 11
of gfx that remain are the four model drawers, which still mirror the registers, and routines whose buffer the
hardware side reads by address.

Then the artificial intelligence of the players, the ball interceptions, the free kick wall, the match, the competition
lists and the first memory card routines: 107 are left. Values now go between routines as references to C++ variables
and structures (`InterceptCandidate`, `TurnBounds`, `TurnHeadings`, `PlayerNumbers`). The 11 of player that remain pass
addresses into the action pipeline's records (`ai_plan_pair_contact` and its callers) or are read before being written.

The C library's text formatting (five files, 1,800 lines) is `libc/format_text.cpp`, a few lines on the host's
`snprintf`: the game only formats `%04X`, `%06X`, `%s` and `%d`. 93 frames are left.

A variable passed as input and output of the same call has two copies on the emulated stack when the call goes to the
original (`abi::OnStack`). Only a copy the callee changed is stored back; before 2026-12-24 the unchanged input replaced
the result. The game itself never took that path, only the checker, which reported it in `ai_intercept_test`.

Then the controllers and the memory card: the Maple bus driver (26 files: the frames built in memory, their answers,
the vblank service) is gone. `input/device_bus.cpp` answers what the game asks of a unit from the pads and from
`hw/memory_card.cpp` (the card's file), at the same frame as before; its routines are declared with
`VS2_DEVICE_FUNCTION`, which the checker never compares, because the originals talk to hardware that is no longer there.
The vibration's parameters are a C++ structure. Sessions that write the card leave the same file, byte by byte. 79 left.

The disc: the Katana SDK's GD file system (21 files: the BIOS commands, the request state machine, the directory tables,
the server run at every vertical blank) is gone. `engine/disc_files.cpp` reads the root directory once, opens files by
name and copies their sectors into the game's memory; a read counts as finished at the next poll, as before. 67 left.

It changes the clock, so the sound baseline was made again: each load spent 64 emulated cycles, sometimes 32,896 (0.16 ms),
waiting for the drive. Against the version before it, all 11,829 pictures of the gate are identical and the sound differs
in one stretch of 2.8 s of 201 s, where a sound starts a fraction of a millisecond earlier (loudness of every 50 ms equal
within about 1%). In two of three competitions one frame of 13,800 differs: the end of a fade-in after a load.

Where they are: engine 9, save 13, player 11, gfx 10, competition 8, sdk 3, hud 5, match 4, sound 2, stadium 1, camera 1. The order for the next stages:

1. (Done) The action words of the players.
2. (Done, but for the model drawers) gfx: vectors and matrices handed to the math routines, and parameter blocks of the drawing calls.
3. (input done, save in part) Message and file blocks of the memory card, with the native memory card.
4. engine and sdk: they disappear with the routines they serve.

## Values the original never wrote (2026-12-24)

Two routines use a local that no path has written, so the original got whatever its stack held: the mode of an action
word for object indices 196 and 201 (`ai_pipeline_resolve_action_word`), and the heading of slot step 7 when no search
chose one. Every frame that leaves the emulated stack changes that garbage, which showed as different matches in 3 of
17 long sessions. Both have a value now: the mode of the candidate, and the heading the record already has.

Found by filling each new `GuestFrame` with a pattern: with these two fixed, 158,000 frames are the same for three
different patterns, so nothing else the sessions reach depends on the old contents of the stack. About 60 more lines
read such words, all harmless (they copy a structure whose unused fields were never set).

## Game memory and the bus (2026-12-24)

`load<T>` and `store<T>` mean the game's own data, and compile to one move on `g_ram`. What sits elsewhere on the
console's bus (registers, video and sound memory, store queues, the RTC) is written `bus::load` / `bus::store`: whole
files that drive a device, single lines in the drawing routines. A build configured with `-DVS2_ADDRESS_CHECK=ON`
prints each line that uses the first kind on an address of the second. Run it over long sessions after touching such
code, with and without `VS2_CHECK_REWRITES=1` (under the checker the drawing routines write the original's store
queues): `g_ram` wraps, so a mistake is otherwise silent.

What is left on `bus::` is the list of what still talks to the console's devices.

## Stack frames in game memory (2026-12-25)

28 more files keep their locals in ordinary variables; their callees take references instead of addresses. 39 files still
have a `GuestFrame`: mostly blocks of bytes for the card, the flash memory and the SDK's start-up, and structures several
functions fill in (the AI's action and target records, the replay camera).

- `ai_serve_request` stores the address of a local in the AI record (+0xAC). A build storing a wrong address there gives
  the same 235,917 pictures, so nothing in those sessions reads through it; the value is kept, it is part of the record.
- The sprite layer's four position look-ups were already emptied in the shipped game: their rewrites do nothing now.
- `competition_start_slot_pairs` differs from its original when no side is chosen (-1): the original writes outside its
  two pairs. The game calls it with side 0 or 1, for which both agree.

- The card's match screen sends its picture to the hardware, which the checker cannot replay. A test build that notes
  the picture and the port in memory instead gives the same as the original in 168 calls: every screen, the play states
  0 to 12, each port pair in front, the steps of the animations.

Checked: both gates, five long sessions (235,917 pictures) and three with won matches (133,722) identical to the build
before; no mismatch in the complete check (five seeds). The end scenes of the cups wait for the sound or the disc, so
the checker cannot replay them: they are covered by reading and by the sessions only.

## The multiply register (2026-12-25)

The rewrites no longer keep MACL, the SH-4's product register, as their originals left it: 199 `SavedMacl` objects are
gone, the multiply helpers only multiply, and the checker does not compare the register. No rewrite outside the model
drawers read it. In `src/game/gfx/model_*` it still carries the address of the normals from the strip emitters to their
leaves. It showed as a mismatch of `maple_get_device_entry` in the attract sequence since `c4f506f`, without effect.
Checked: both gates and 235,917 pictures of five sessions identical, no mismatch in the complete check.

## The camera record (2026-12-26)

The first record with named fields: the match camera, the 240 bytes that context +28 points to
(`game/camera/camera_record.h`). Its code was spread over camera, player, hud and stadium, much of it under `player_*`
names. The structure lies over game memory, so it mixes freely with code that still uses offsets and the layout does not
change.

The lines that touch the record were found by noting the address of every load and store in six sessions, not by reading
names. A line that also reaches other records was left alone. In the functions that changed, every access through the
same variable was converted, the ones no session runs included, and a temporary `static_assert` on each one checked that
its old offset is the offset of the new field. Game memory, hashed at every render of six sessions (about 190,000
frames), is the same as before the change.

A second pass followed the record through the code itself, from where it is read from the context into every parameter
that receives it, which covers what the sessions never run. The loops and tables that walked it by offset are written
over the fields, and the dozen names different files had for context +28 are `match_camera(context)` or
`camera_address(context)`.

Then the functions were changed to take a `camera::CameraRecord&` in place of its address. This showed that the second
pass had missed some: functions reached only through tables in game memory, and two small wrapper classes, still read
the record by offset. They use the fields now. A structure that lies over game memory marks itself with a
`kInGameMemory` member, and code that calls through a table or by number turns the address it is given into a reference
to that memory, not a copy. Game memory at every render of the same six sessions is again unchanged.

The functions that only work on the camera then moved from `player/` and `match/` to `src/game/camera/` and took
`camera_*` names: 68 of them, plus one that was already there. Their addresses are unchanged.

Still to do before the record can leave game memory: tables and calls by number still carry its address.

## The menu screens' state (2026-12-27)

The second record: the 20 bytes at 0C2DB4A0 that the menu screens share (`game/menu/menu_state.h`): two cursors, a
state byte for each port on the save selection, the three entries of the sound options and the count of frames a
direction has been held. It ends where the saved settings begin. Unlike the camera record it is not reached through a
pointer, so each file named its address for itself; they now use `menu::state()`.

Random input does not open several of these screens, so `tools/compare_memory.py` also plays three scripted sessions
that do. Game memory is the same as before the change at every render of all nine sessions.

## The saved settings record (2026-12-27)

The third record: the 2280 bytes from 0C2DB4B4 to the save data block (`game/save/settings_record.h`), which hold the
settings, the statistics, the team rankings and the image saved to the memory card. 66 files reached into it under
about a dozen different base names; they now use the fields of `save::settings()`. Fields whose meaning is not
established are named after their offset.

Some accesses still compute an address from `save::kSettingsAddress`:

- the card image as a whole (checksum, fills and word copies);
- calls that take an address;
- indexes that nothing bounds to the size of the array, such as a mode taken modulo 6 from a signed halfword. The
  original would read the neighbouring bytes, and indexing a C++ array out of range would be undefined.

Game memory is the same as before the change at every render of the nine sessions of `tools/compare_memory.py`.

## The competition records (2026-12-27)

The league session, the packed session kept in saves, the knockout bracket, the group stage, the qualified teams and
the competition record are described in `game/competition/records.h`. All are fixed blocks of game memory, most
reached through a pointer the game sets up once. They were converted in two steps, the session record last.

The records keep a header of bytes that several screens use for different things, so some fields are named after
their offset. Cells and results picked by a cursor or a match index that nothing bounds are still addressed.

Game memory is the same as before the change at every render of the nine sessions of `tools/compare_memory.py`.
Those sessions run 412 of the 511 changed lines of the first step and 372 of the 438 of the session record's; the
other lines were checked one by one against the previous offsets.
