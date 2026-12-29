Virtua Striker 2 (Dreamcast) as a native program. **You need your own disc image** (`.cdi`, USA version): no game files are
included. The port is unfinished; the README says what works and what is left.

New in v0.2.0:

- The game no longer contains the interpreter of the console's processor: it is only in the program used to check the port
  against the original.
- The camera, the menu screens, the saved settings and the competitions now keep their data in C++ structures, a step
  towards code that does not depend on the console's memory layout.

The game is meant to play the same as in v0.1.2. League and tournament screens changed the most inside, so reports about them
are especially welcome.

New in v0.1.2:

- Shorter sound delay on Bluetooth adapters and other outputs that take sound in large blocks.
- Sound that starts late or is interrupted no longer leaves everything after it delayed.

New in v0.1.1:

- Sounds are smoothed between samples, like on the console: much less hiss.
- Launcher: the mouse works in the window that chooses the disc image.

| System | Package |
|---|---|
| Windows 10 or later | `windows-x86_64.zip` |
| Linux, Intel or AMD | `linux-x86_64.tar.gz` |
| Linux, ARM | `linux-arm64.tar.gz` |
| macOS, Apple Silicon | `macos-arm64.tar.gz` (added later than the others: GitHub is often short of Macs to build it on) |

Unpack the whole folder and read `READ ME FIRST.txt`, then start `vs2-launcher`. The programs are not signed, so Windows and
macOS warn about them or block them; the text file says what to do.

GitHub's machines built the packages and checked that both programs start, without a game disc. The game itself has been
tested mostly on Linux: nobody has played it on a real Windows PC or a Mac yet, so reports are welcome.
