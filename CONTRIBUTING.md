# Contributing

The project is unfinished and open to anyone who wants to develop it. You may use, change and share it under its
[licence](LICENSE). Pull requests and issues are welcome, but the original author is not working on it at the moment, so
answers may take long or not come. You never need permission to fork it and continue on your own.

## Never commit copyrighted files

This is the one rule with no exceptions. Keep out of commits, issues and pull requests:

- disc images and files extracted from them
- anything under `extract/` or `work/`
- machine-generated listings of the original program's code
- libraries, headers, documentation or symbol databases from Sega's development kit
- screenshots, sound recordings, saves or texture dumps from the game
- code from other projects whose licence is not compatible with the GPL, version 3

`.gitignore` covers the usual places, but check `git status` before every commit. If something slips in, removing it in a
later commit is not enough: it has to be removed from the history.

## Getting started

1. Build the game as described in the [README](README.md). Building needs no game files; running and testing need your own
   disc image.
2. Read [docs/08](docs/08-source-architecture.md) for the structure of the code and [docs/06](docs/06-native-port.md) for
   the runtime and its diagnostics.
3. Pick something from [docs/11](docs/11-next-steps.md), or fix what bothers you.

## Testing a change

The game is deterministic when its input is scripted, so most changes can be checked automatically. Before you change
anything, record a baseline with an unmodified build:

```bash
tools/gate.sh <disc.cdi> --rebase
tools/gate.sh <disc.cdi> --4x3 --rebase
```

After the change, compare with it:

```bash
tools/gate.sh <disc.cdi>          # hashes of every frame and of the sound, 16:9
tools/gate.sh <disc.cdi> --4x3    # the same in 4:3
tools/check.sh <disc.cdi>         # every rewritten function against the original code; takes longer
```

- A change that should not alter behaviour must keep both gates identical.
- A change that only reorganises code or data must also leave the game's memory unchanged. Keep a copy of the program
  from before the change and run `tools/compare_memory.py <old vs2> <new vs2> <disc.cdi>`; it also opens the menu
  screens that random input does not reach.
- A performance change should show a gain in `tools/bench.sh ab`.
- If a change is meant to alter the picture or the sound, say so, check the result by eye and ear, then record a new
  baseline.

## Style

- C++17, formatted with the `.clang-format` in the repository.
- Code, comments, documentation and commit messages are in English.
- Comments explain what the code cannot say by itself. Name things after what they mean in the game.
- Keep commits small, and say in the message what changed and how it was checked.
