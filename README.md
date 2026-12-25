# Open Striker 2

A native port of **Virtua Striker 2** (Sega Dreamcast, USA version) to Linux, Windows and macOS. The game's code is
rewritten by hand in C++ and runs directly on the PC, with native replacements for the console's graphics, sound, input, saves and disc.
There is no CPU emulator in the loop.

**This repository contains no game files.** Anyone can build it, but to play you need your own disc image of
the game.

## Status

**Playable, but unfinished, and open to developers who want to take it further.** Matches, competitions, two players, saves,
sound and music work. The main work left:

- the game's data still lives in an emulated 16 MB console memory, with the original's addresses and layouts
- 39 source files still use the emulated stack
- timing still follows a model of the console instead of the real display and sound card
- a few system services (console information, settings in flash memory) still go through a BIOS replacement
- it has mostly been tested by scripted play, on one Linux PC; more play by hand, other graphics cards and other controllers
  would help
- the Windows version gives the same frames and sound as the Linux one under Wine, but nobody has played it on Windows yet;
  the macOS version builds and its launcher starts on Apple Silicon, but nobody has played it on a Mac yet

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
- anything generated from the disc
- machine-generated listings of the original program's code
- files from Sega's development kit: libraries, headers, documentation, symbol databases
- screenshots, recordings, save files and texture dumps that contain the game's art or sound

Building needs no game files, and a build contains none. The game reads its program data and assets from your own disc
image while it runs. Please do not ask for disc images here.

## How to play

Download a ready-made package or build the game from this source code, then play it with your own disc image.

### 1. Check what you need

- A 64-bit computer with Linux, Windows 10 or later, or macOS, and a graphics card with OpenGL 3.3 (integrated graphics are
  fine). Intel, AMD and ARM processors work, including Apple's
- Your own copy of **Virtua Striker 2 for the Dreamcast, USA version**, as a `.cdi` image file. It is only needed to play, not
  to build. Other regions and other formats, such as `.gdi` and `.chd`, do not work yet; the game checks the image when it
  starts. [docs/01](docs/01-disc-image.md) describes the expected layout.

This project does not supply the image or help find one.

### 2. Download a package

The [releases page](https://github.com/offsidebit/open-striker-2/releases/latest) has packages for Linux (`linux-x86_64`,
`linux-arm64`), Windows (`windows-x86_64`) and, when GitHub had a Mac free to build it, Apple Silicon (`macos-arm64`).
Unpack the whole folder, read `READ ME FIRST.txt` in it, and start `vs2-launcher`: continue with [step 4](#4-play), without
the `build/` in its paths.

- **Linux:** needs glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36) and SDL2, FreeType and fontconfig, which most
  desktops have.
- **Windows and macOS:** the programs are not signed, so the system warns about them or blocks them; the text file says what
  to do.

GitHub builds the packages from this source code, by [this workflow](.github/workflows/build.yml), and checks that both
programs start. For an Intel Mac or any other system, build the game yourself.

### 3. Or build it yourself

**Debian or Ubuntu:**

```bash
sudo apt install git build-essential cmake pkg-config python3 libsdl2-dev zlib1g-dev libgl-dev libfreetype-dev libfontconfig-dev
```

**Other Linux distributions:** install the same tools: Git, a C++17 compiler, CMake, Python 3, and the development files for
SDL2, zlib, OpenGL, FreeType and fontconfig. On an ARM computer, also the SIMDe headers (`libsimde-dev`).

**Windows:** install [MSYS2](https://www.msys2.org), open its **UCRT64** terminal (not the other ones) and run:

```bash
pacman -S --needed git mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,pkgconf,SDL2,zlib,freetype}
```

Do the next step in the same terminal.

**macOS:** install [Homebrew](https://brew.sh), then:

```bash
xcode-select --install
brew install cmake pkgconf sdl2 freetype simde
```

**Then, on every system:**

```bash
git clone https://github.com/offsidebit/open-striker-2.git
cd open-striker-2
./build.sh
```

Optional, on Linux with GCC: a slower build that needs about 12% less CPU while playing. It plays some matches by itself to see which code
matters, so it does need the disc image:

```bash
./build.sh --tuned "/path/to/Virtua Striker 2 (USA).cdi"
```

### 4. Play

```bash
build/vs2-launcher
```

On Windows you can also double-click `vs2-launcher.exe` in the `build` folder.

1. Click **Game disc** and choose your `.cdi` file. Keep the file: the game reads from it every time you play.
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
| The launcher says it is not a disc image of the game, or the game says it is not the supported release | The image is from another region, is modified, or is in another format |
| `build/vs2-launcher` was not built | Install the FreeType development files (on Linux also fontconfig), then build again |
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
saves and texture packs live in `~/.local/share/vs2-native/` on Linux, `%APPDATA%\vs2-native\` on Windows and
`~/Library/Application Support/vs2-native/` on macOS.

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
