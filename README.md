# Virtua Striker 2 (USA) — native Linux port

**Status: playable.** The game is statically recompiled from its SH-4
machine code into C++ and runs natively on Linux with hand-written replacements
for the Dreamcast hardware (graphics, sound, input, saves, disc). No emulator.

```bash
./build.sh "/path/to/Virtua Striker 2 (USA).cdi"      # needs: cmake, g++, python3, SDL2, zlib, OpenGL 3.3
build/vs2 "/path/to/Virtua Striker 2 (USA).cdi"
```

Controls: arrows = D-pad, Z/X = A/B, A/S = X/Y, Enter = Start, Q/W = triggers,
F11 = fullscreen, Tab = unthrottled, Esc = quit (gamepads work through SDL).
Options: `--widescreen`, `--msaa N`, `--no-vsync`, `--original` (see `build/vs2 --help`).

`build/vs2-launcher` (needs FreeType and fontconfig to build) is a window for all of that: pick the disc, the
image options and the controls, then press Play. There are two players: the first controller goes to player 1, the
second to player 2. To change a control, click it and press anything - a key, a mouse button, or any button, hat or
axis of any joystick - and it is detected, with the joystick it came from. The settings live in `~/.local/share/vs2-native/config.ini`; the game reads the
controls from that file whether or not it was started from the launcher.

## Source layout

```
src/
  cpu/        SH-4 context, CPU services (interrupts, SLEEP, TRAPA), the runtime
              the recompiled code runs on, and the reference interpreter
  hw/         the Dreamcast hardware: memory map, system bus + video registers +
              controller/VMU + GD-ROM (holly), tile accelerator, sound chip, BIOS
  platform/   the host side: SDL window and frame loop (main.cpp), input, diagnostics,
              display-list conversion, texture cache, OpenGL renderer, PNG
  port/       changes this port makes to the game: widescreen, idle waits,
              native coroutines for the game's task system
  game/       game functions rewritten by hand as readable C++ (they replace the
              recompiled originals, which stay available as <name>_orig)
  devtools/   headless runner on the interpreter (boot trace used by build.sh), FPU-mode audit
tools/
  recomp/     the SH-4 recompiler, instruction semantics, and the
              knowledge they use: names.txt (function names), idle_loops.txt
  vs2tool/    asset inspection tool (C++)
  *.py *.sh   disc extraction, asset decoders, benchmark/oracle, naming checks
gen/          generated from YOUR disc by build.sh (program image, recompiled
              code, asset table) - never committed
docs/         how everything works, 01 to 08 (source architecture)
build/        CMake build tree
work/         scratch space, never committed
```

## Documentation

| doc | contents |
|---|---|
| [01](docs/01-disc-image.md) | the GD-ROM image and its extraction |
| [02](docs/02-executable-and-engine.md) | the executable, the engine, the SDK inside it |
| [03](docs/03-asset-formats.md) | models, textures, sound banks |
| [06](docs/06-native-port.md) | the native port: recompiler, runtime, hardware, timing, naming |
| [07](docs/07-optimization.md) | performance work and how it was measured |
| [08](docs/08-source-architecture.md) | source architecture, readable code, hand rewrites |
| [09](docs/09-renderer-migration.md) | plan: renderer from PowerVR command emulation to native scene submission |

> The game data is © SEGA. Nothing derived from the disc (`extract/`, `gen/`) may be published; the port builds from the user's own disc.
