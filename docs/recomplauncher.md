# RecompLauncher

bros35 supplies its own setup and settings profile: [`recomplauncher.json`](../recomplauncher.json) at the root of
the repository, a plain file to edit by hand. The integration targets these RecompLauncher interfaces:

- [PR #12](https://github.com/elripalda/RecompLauncher/pull/12): discovery of the manifest embedded
  in a standalone AppImage. Full Linux integration needs this feature.
- [PR #22](https://github.com/elripalda/RecompLauncher/pull/22): named game inputs. The manifest's
  Easy Setup flow needs this feature on Windows and Linux.

Older launcher builds do not provide the complete flow. They can still launch bros35 after setup in its own start
screen.

## Setup

Choose your own **Super Mario Bros. 35 v1.0.2**, extracted: a folder holding the `exefs` and `romfs` of the game with
its 1.0.2 update. bros35 validates the main module's build ID and the required game files before building its code.
It takes only that extracted folder, and no keys.

The extracted files are copied/linked into bros35's data folder. Setup and compilation can take a few minutes;
RecompLauncher sets no time limit. Cancelling preserves saves, and retrying can reuse validated staged files. An
interrupted code build restarts compilation from those files.

Windows uses its installation folder for settings, saves and prepared game files. Linux uses `$XDG_DATA_HOME/bros35`
(normally `~/.local/share/bros35`). The profile doesn't pass these paths: the game picks the same folders itself
(`runtime/paths.c`), and the profile lists both places, using the Windows one when `bros35.exe` is next to it.
Preparation creates a default INI only when none exists; existing settings are retained. RecompLauncher edits the
same INI that the in-game menu edits.

Play goes directly into the game.

Only the `save` folder is declared for backups/cloud saves. Game files, caches and generated code are excluded.

## Command line

```text
bros35 --prepare --game=<folder or .nup>
bros35 --play
bros35 --preload-shaders
```

The Windows executable and Linux AppImage accept the same options. Both `--game=PATH` and `--game PATH` forms work.
Quote an entire argument when a path has spaces. Input paths are made absolute before changing to the data folder.
`--data-root=PATH` selects an explicit data folder for both setup and play; existing `LARECOMP_DATA_ROOT`
development/test overrides still work when no CLI override is provided.

`--prepare` opens no window and returns 0 only when the prepared game is ready. It prints flushed
`progress <0..1> <message>` lines on stdout and writes detailed English diagnostics to `bros35-setup.log` in the data
folder. Invalid arguments return 2; setup failures return 1. A closed progress pipe cancels the operation and ends
compiler subprocesses. No game content or compilation output is downloaded by this command beyond the project's
existing toolchain. The selected folder's or package's path and file metadata are recorded locally to identify repeat setup.

## Packaging and validation

`recomplauncher.json` at the repository root is the one profile for Windows and Linux: edit it directly, there is no
generator. `make dist` copies it beside `bros35.exe`. Linux packaging copies it as a regular `/recomplauncher.json`
at the AppDir root. AppImage program entries name the release image; the launcher's reader rebinds them when renamed.

Run `python tools/test_recomplauncher.py` for manifest contracts, optionally passing `--schema` with the published
schema (https://recomplauncher.com/schema/recomplauncher.json). Compile `tools/test_launcher_cli.c` together with
`runtime/launcher_cli.c` and pass the result with `--parser`; pass the runtime or AppImage with `--exe` for headless
tests using only synthetic files and an isolated data/save folder.

Tests without real game content do not prove successful import, live game launch, controller behavior or save
synchronization. Those require a user's own game and supported hardware.

## What the profile gives players

- Easy Setup: pick the extracted game folder or the `.nup` package, the launcher runs `--prepare` and then Play starts `--play`.
- Settings on the game's page and in Big Picture, in groups; the Cheats group stays under Show Advanced Options.
- Save backups and cloud saves for the `save` folder only, on Windows and Linux.
- The log folder (each start writes a new log there, named by its date and time; the newest 10 are kept), so a crash
  report carries the session's log, and buttons to open the save and log folders and to clear the shader cache
  (`cache/`; it is built again on the next start).
- Looks (ReShade filters) are told the game draws with Vulkan.

To change something, edit `recomplauncher.json` and run `python tools/test_recomplauncher.py --schema <schema>`. A
new setting needs the same key the game writes to `bros35.ini` (`runtime/settings.c`); the test checks that.
