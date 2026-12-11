# Contributing to bros35

Thanks for wanting to help! Bug reports, testing on different hardware and code contributions are all welcome.

## The one hard rule: no Nintendo files

Nothing owned by Nintendo may ever be committed or attached to an issue or pull request:

- no copies of the game in any form
- no extracted game files (`extracted/`), no generated code (`generated/`), no game code libraries (`bros35game.*`)
- no game assets of any kind: textures, music, sounds, text, course data - also not "just one file for testing"

Pull requests that include Nintendo files can't be merged. Screenshots and short clips of the game in bug reports are fine.

### Bug reporting; Feature requests

Please report bugs with the **Bug report** form on [Issues](https://github.com/gminustwo/bros35/issues/new/choose).
A bug report needs the log of the play session where the problem happened: [Reporting a problem](README.md#reporting-a-problem)
says where it is and what else helps.

Request features on [Discussions > Feature Requests](https://github.com/gminustwo/bros35/discussions/new?category=feature-requests),
where others can upvote them. If someone asked already, upvote theirs instead.

## Building

You need your own Super Mario Bros. 35 game files, version 1.0.2: the `exefs` and `romfs` folders of the game with its
1.0.2 update. Set them up on the start screen, or put them in `extracted/`; then `make gen` once to recompile the game
code from them (its `main`, `sdk` and `subsdk0` modules), and `make all -j` for the program (`build/bros35`) and the game
code library (`build/bros35game.*`). On Windows, [docs/BUILD-windows.md](docs/BUILD-windows.md) has the one-time setup
and packaging. The online server is a program of its own: [docs/server.md](docs/server.md).

## Project layout

- `tools/gen.py` - the recompiler: translates the game's executables into C (`generated/`, never committed).
  `tools/patches.py` holds code patches applied during generation; every patch site checks the original instruction
  word, so a wrong address fails loudly instead of silently.
- `runtime/` - the host side:
  - `kernel.c`, `loader.c`, `services/` - the Switch OS replacement (`net.c` and `ssl.c`: the game's connections)
  - `hle/` - host implementations of SDK functions (input, movies, heaps, ...) and the game's own features:
    `offline.c` answers the online-side SDK calls Nintendo's closed servers used to, `practice.c` is Course Practice,
    `playpad.c` what the controller's face buttons do in play
  - `net/` - online play: where the game's connections go (`online.c`), bot matches (`bots.c`) and the copy of the
    server the game runs for them (`localnex.c`), the NEX wire formats (`nexwire.c`)
  - `nvn/` - the graphics layer: command recording (`cmdbuf.c`), the Vulkan renderer (`vulkan/`, on every system:
    macOS through MoltenVK), the shader translator (`maxwell/translate.c`)
  - `ui/` - the ImGui overlay menu and the start screen
  - `platform/` - what differs per OS (`windows.c`, `linux.c`, `macos.c`; `posix.c` for what Linux and macOS share)
- `server/` - `bros35-server`, the online server: logins, lobbies, the match relay, bots that replay recorded runs,
  Coin Ranking ([docs/server.md](docs/server.md))

## Testing your change

- Build cleanly on your platform (`make all -j`). If you touch shared rendering code, say which OS / GPU you tested -
  MoltenVK (macOS) lacks some features desktop drivers have (geometry shaders, for one).
- Test in game, and look at the result: a fix isn't verified until you've seen it work.
- Scripted test runs: `tools/shot.sh <frame> [seconds]` runs the game with `LARECOMP_*` environment hooks (scripted
  input and the like) and saves a screenshot. Many debug hooks are documented where they're defined - grep for
  `getenv("LARECOMP_`. Give test runs a scratch save folder (`LARECOMP_SAVE_DIR`) so your own saves stay untouched.
- Per-boot state must be reset when the game reboots in place (back to the start screen): use an `RT_ON_RESET` hook
  (see `runtime/hle.h`).

## Code style

- Match the surrounding code: its naming, structure and comment density. Comments explain *why* (what the game does,
  what an address is, which scene or bug showed the problem), not what the next line does.
- Settings get short labels and a one-paragraph description, in the menu's own style.

## Pull requests

- Open them against `main`. Keep each focused on one change; small is easier to review.
- Describe what changed, why, and how you tested it (platform, GPU, screenshots).
- Don't include personal paths or information in code, comments or commit messages.

## License

By contributing, you agree that your contributions are licensed under the project's [MIT License](LICENSE).
