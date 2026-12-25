# Open Striker 2

A native Linux port of **Virtua Striker 2** (Sega Dreamcast, USA version). The game's code is rewritten by hand in
C++ and runs directly on the PC, with native replacements for the console's graphics, sound, input, saves and disc.
There is no CPU emulator in the loop.

**This repository contains no game files.** You need your own disc image of the game to build and play it.

## Status

**Playable, but unfinished, and open to developers who want to take it further.** Matches, competitions, two players, saves,
sound and music work. The main work left:

- the game's data still lives in an emulated 16 MB console memory, with the original's addresses and layouts
- 39 source files still use the emulated stack
- timing still follows a model of the console instead of the real display and sound card
- a few system services (console information, settings in flash memory) still go through a BIOS replacement
- it has mostly been tested by scripted play, on one Linux PC; more play by hand, other graphics cards and other
  controllers would help

The original author does not plan to finish it for now. Contributions and forks are welcome:
[docs/11](docs/11-next-steps.md) has the details of what is left, and [CONTRIBUTING.md](CONTRIBUTING.md) explains how to
work on it.

## Features

- 16:9 widescreen with a wider field of view, and an option to move the match HUD to the screen edges
- Higher internal resolution, MSAA, supersampling and anisotropic filtering
- Texture upscaling and custom texture packs
- A launcher for the disc, the picture options and the controls
- Two players, with keyboard, mouse or any joystick; bindings are detected when you press a button
- The game's six text languages

## No copyrighted files

The game, its program and its assets are © SEGA. **None of them are in this repository, and none may be added to it.**
That covers:

- disc images (`.cdi`, `.gdi`, `.chd`, `.iso`) and any file extracted from them: programs, models, textures, sounds, music
- anything generated from the disc, such as `extract/` and `gen/`
- machine-generated listings of the original program's code
- files from Sega's development kit: libraries, headers, documentation, symbol databases
- screenshots, recordings, save files and texture dumps that contain the game's art or sound

`build.sh` extracts what it needs from your own disc image, on your own computer. A binary you build **embeds part of the
original program**, so do not share builds either. Please do not ask for disc images or prebuilt binaries here.

## How to play

There is no download that is ready to run: you build the game from your own disc image. It is a few commands and takes a
few minutes.

### 1. Check what you need

- A PC with 64-bit Linux (x86-64) and a graphics card with OpenGL 3.3 (integrated graphics are fine)
- Your own copy of **Virtua Striker 2 for the Dreamcast, USA version**, as a `.cdi` image file. Other regions and other
  formats, such as `.gdi` and `.chd`, do not work yet. The build looks for the game's files inside the image and warns
  you if they come from a different release. [docs/01](docs/01-disc-image.md) describes the expected layout.

This project does not supply the image or help find one.

### 2. Install the build tools

On Debian or Ubuntu:

```bash
sudo apt install git build-essential cmake pkg-config python3 libsdl2-dev zlib1g-dev libgl-dev libfreetype-dev libfontconfig-dev
```

On other distributions, install the same tools: Git, a C++17 compiler, CMake, Python 3, and the development files for SDL2,
zlib, OpenGL, FreeType and fontconfig.

### 3. Download and build

```bash
git clone https://github.com/offsidebit/open-striker-2.git
cd open-striker-2
./build.sh "/path/to/Virtua Striker 2 (USA).cdi"
```

Add `--tuned` at the end for a slower build that needs about 12% less CPU while playing.

### 4. Play

```bash
build/vs2-launcher
```

1. Click **Game disc** and choose the same `.cdi` file. Keep the file: the game reads its models, textures and sounds from
   it while you play.
2. Choose the picture options. The *Default* preset suits most PCs; if the game is slow, lower **Internal resolution** and
   **Anti-aliasing**.
3. In the **Controls** tab, check your keyboard or joystick. To change a control, click it and press the new button.
4. Press **Play**.

The game also starts without the launcher; `build/vs2 --help` lists every option:

```bash
build/vs2 --widescreen --fullscreen "/path/to/Virtua Striker 2 (USA).cdi"
```

### If something goes wrong

| Problem | What to try |
|---|---|
| `... not found on disc` or `differs from the supported release` while building | The image is not the USA release, or is in another format |
| `build/vs2-launcher` was not built | Install the FreeType and fontconfig development files, then build again |
| The game closes right away | Start the launcher or `build/vs2` from a terminal and read the message |
| The game is slow | Use internal resolution 1x or 2x, and turn off supersampling and texture upscaling |

### Default keys

| Key | Action |
|---|---|
| Arrows | D-pad |
| Z, X | A, B |
| A, S | X, Y |
| Q, W | L, R triggers |
| Enter | Start |
| F11 | Fullscreen |
| Tab | Run without the speed limit |
| Esc | Quit |

The first controller goes to player 1 and the second to player 2. The launcher's *Controls* tab changes any of it. Settings,
saves and texture packs live in `~/.local/share/vs2-native/`.

## Source layout

```
src/game/       the game itself, rewritten as readable C++
src/hw/         the console's hardware as the game sees it: memory map, video registers, sound, disc, BIOS
src/render/     the scene and the OpenGL renderer
src/platform/   the PC side: window, frame loop, input, diagnostics
src/cpu/        the runner for original code, used as the reference when rewrites are checked
src/launcher/   the launcher
tools/          disc extraction, asset decoders, tests and measurements
docs/           how everything works
```

## Documentation

| Document | Contents |
|---|---|
| [01](docs/01-disc-image.md) | The disc image and its extraction |
| [02](docs/02-executable-and-engine.md) | The original executable and its engine |
| [03](docs/03-asset-formats.md) | Models, textures and sound banks |
| [06](docs/06-native-port.md) | The native port: runtime, hardware, timing, diagnostics |
| [07](docs/07-optimization.md) | Performance work and how it was measured |
| [08](docs/08-source-architecture.md) | Source architecture |
| [09](docs/09-renderer-migration.md) | From graphics-chip emulation to a native renderer |
| [10](docs/10-sound-driver.md) | The sound driver |
| [11](docs/11-next-steps.md) | Status and what is left |
| [12](docs/12-guest-data-removal.md) | Moving the game's data out of emulated memory |
| [13](docs/13-gpu-transform.md) | Experimental model transforms on the GPU |

The numbering has gaps because outdated documents were removed.

## Licence

The code and documentation written for this project are free software under the
[GNU General Public License, version 3](LICENSE) or, at your option, any later version. They come without any warranty.

The licence covers only this project's own work. It grants no rights to Virtua Striker 2, its program, its assets or its
name. The port was written by studying the original program, so check what the law where you live allows before you use or
redistribute it.

This is an unofficial fan project. It is not affiliated with or endorsed by SEGA. "Virtua Striker", "Dreamcast" and "SEGA"
are trademarks of their owner and are used here only to say what the software works with.
