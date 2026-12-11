# bros35 on macOS (Apple Silicon)

Status: part of each release (`bros35-<version>-macOS.dmg`). The game code is built for Apple Silicon: Intel Macs
aren't supported.

The renderer is the same Vulkan renderer as on Windows and Linux, on MoltenVK (Vulkan on Metal, bundled). The first
time a new shader is drawn MoltenVK compiles it for Metal, which can show as a brief hitch; later runs use the caches
(`cache/` in the data folder, saved when the app quits).

## Running the app
1. Open the release's `bros35-<version>-macOS.dmg` and drag `bros35.app` onto Applications (or anywhere).
   A build you made yourself opens directly. A downloaded one is ad-hoc signed, not notarized, and macOS marks it
   and every file in it as downloaded: it refuses the app, and stops the generator and zig inside it when the start
   screen runs them. Clear the mark once in Terminal (again after each update):

       xattr -dr com.apple.quarantine /Applications/bros35.app

2. The start screen asks for your own game files: choose the folder that holds `exefs` and `romfs` (or your `.nup`
   package), then **Set up**. It copies what it needs and recompiles the game for your Mac (once).
3. Press **Play**.

Needs: a Mac with Apple Silicon (M1 or newer) and macOS 15 or newer, and about 1 GB of free disk space once set up
(about 2 GB more while the setup builds the game code).

Everything the app writes lives in `~/Library/Application Support/io.github.bros35`: game files (`extracted/`), the
game code library, saves, settings (`bros35.ini`), shader caches. Each start writes a new log in its `logs` folder,
named by the date and time it started, and keeps the newest 10: attach the one from the session with the problem to a
bug report. "Delete game files" on the start screen removes the copied game files again.
`LARECOMP_DATA_ROOT=<dir>` uses another folder.

## Building from source
Needs Xcode (or its command line tools), CMake, Ninja, Python 3 and OpenSSL 3 for online play
(`brew install cmake ninja openssl@3`; without OpenSSL the game's connections are all refused). From the repo root:

    make deps           # once: SDL3, LGPL FFmpeg, the Vulkan loader, MoltenVK, shaderc and the Vulkan / VMA headers
                        # from pinned sources into build/deps (built for macOS 15), plus Python 3.12 for the helper
    make all -j         # -> build/bros35, the start screen (no game code yet)

The app itself holds no game code. Either set up the game files on its start screen (it then needs the generator and
the compiler, below), or recompile the game in the checkout:

    python3 -m venv tools/venv && tools/venv/bin/pip install capstone==5.0.9 unicorn==2.1.4 lz4==4.4.5
    # your own game files as extracted/exefs, extracted/romfs (the game reads romfs/ in place)
    make gen            # once: recompile the game from extracted/exefs (main, sdk, subsdk0)
    make all -j         # -> build/bros35 and the game code library build/bros35game.dylib

Run `./build/bros35` from the repo root: with `extracted/` in the starting folder it uses that folder for everything
(dev mode) instead of `~/Library/Application Support/io.github.bros35`.

## The app
    make gen-helper     # the game code generator without Python (build/helper/primegen)
    tools/fetch_zig.sh  # the compiler the start screen builds the game code with (build/zig)
    make app            # -> build/bros35.app (runs on macOS 15+; no game code or game files inside)
    make dmg            # -> build/dist/bros35-<version>-macOS.dmg (the app next to an Applications shortcut)

`make app` builds the runtime again in `build/mac15` against `build/deps` and packages it with
`tools/bundle_macos.sh`: the executable in `Contents/MacOS`, its libraries and MoltenVK in `Contents/Frameworks`,
MoltenVK's ICD file in `Contents/Resources/vulkan/icd.d` (where the Vulkan loader looks inside an app; the runtime also
points `VK_DRIVER_FILES` there), and the generator, zig and the game code's headers in `Contents/Resources`. The app
is ad-hoc signed.

## Debugging
- The `LARECOMP_*` test variables work as on the other systems (each is documented where it's read: grep for
  `getenv("LARECOMP_`), e.g. `LARECOMP_SHOT_AT=<frame>,...` with `LARECOMP_SHOT_DIR=<dir>`.
- `LARECOMP_VK_VALIDATION=1`: the Khronos validation layer, if installed (`brew install vulkan-validationlayers`,
  then `VK_ADD_LAYER_PATH=/opt/homebrew/share/vulkan/explicit_layer.d`).
- `LARECOMP_LAUNCHER_EXTRACT=<folder>`: the start screen's setup from that folder, logged, then exit.
