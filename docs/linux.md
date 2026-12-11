# bros35 on Linux (x86-64)

Status: the x86-64 AppImage is part of each release and runs on desktop Linux and the Steam Deck. An aarch64 AppImage
can be built (below) but isn't released.

## Steam Deck
The Steam Deck runs the x86-64 AppImage (current SteamOS has a newer glibc than the 2.35 it needs, RADV, and an AVX2
CPU). Set it up once in Desktop Mode; play it from Game Mode afterwards:

1. In Desktop Mode, copy `bros35-<version>-linux-x86_64.AppImage` somewhere in your home folder (e.g. `~/Games/bros35/`).
   In Dolphin: right-click it -> Properties -> Permissions -> "Is executable" (or `chmod +x` in Konsole).
2. Copy your own game files (the folder holding `exefs` and `romfs`, or your `.nup` package) onto the Deck or its SD
   card.
3. Start the AppImage. On the start screen pick them, then **Set up**. It copies what it needs to `~/.local/share/bros35`
   (about 1 GB) and recompiles the game for the Deck, which takes a while there. Your copied game files can be deleted
   afterwards.
4. Add it to Steam: Steam (desktop) -> Games -> Add a Non-Steam Game to My Library -> Browse, set the file type to
   "All Files", pick the AppImage. It then shows up in Game Mode.

The folder picker is a desktop file dialog, which is why the setup is done in Desktop Mode. In Game Mode the Deck's
controls arrive as Steam's Xbox controller.

## Running the AppImage
    chmod +x bros35-<version>-linux-x86_64.AppImage
    ./bros35-<version>-linux-x86_64.AppImage

Needs: a distribution with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36, Arch, ...), a Vulkan 1.3 driver
(Mesa RADV / ANV / NVK, or NVIDIA's), and a CPU with SSE4.2 (2008 or newer; with AVX2, 2013 or newer, the game code is
built to run faster). The start screen asks for your own game files and sets them up.

Everything the app writes lives in `~/.local/share/bros35` (`$XDG_DATA_HOME/bros35`): game files (`extracted/`), saves,
settings (`bros35.ini`), shader caches. Each start writes a new log in its `logs` folder, named by the date and time it
started, and keeps the newest 10: attach the one from the session with the problem to a bug report.
`LARECOMP_DATA_ROOT=<dir>` uses another folder.

Controllers work as on the other systems (SDL3's gamepad support, bundled): Xbox, PlayStation (DualShock 4,
DualSense), Switch Pro / Joy-Con, 8BitDo and other pads through the kernel's drivers, plugged in or paired while the
game runs. For SDL's own drivers (rumble and LEDs on PlayStation / Switch pads) the user needs access to
`/dev/hidraw*`, which most distributions give with Steam's udev rules (`steam-devices`, or Steam installed); without
them the controller still works through the kernel driver. Started from Steam with Steam Input on, the game sees
Steam's virtual Xbox controller.

If the AppImage won't start with a FUSE error, install your distribution's `fuse3` package (the AppImage runtime
needs `fusermount3`), or run it as `./bros35-...-linux-x86_64.AppImage --appimage-extract-and-run`.

## Building from source
Ubuntu / Debian packages (other distributions: the same libraries under their names; SDL3 3.2 or newer):

    sudo apt install clang lld make pkg-config python3-venv libsdl3-dev libavformat-dev libavcodec-dev \
        libavutil-dev libswscale-dev libvulkan-dev libshaderc-dev libvulkan-memory-allocator-dev libssl-dev \
        glslc vulkan-tools

Then from the repo root:

    python3 -m venv tools/venv && tools/venv/bin/pip install lz4 capstone unicorn
    make all -j     # the start screen only (no game code yet): set up the game files there, or put extracted/ here
    make gen        # once: recompile the game from your own game files (main, sdk, subsdk0)
    make all -j     # -> build/bros35 and the game code library build/bros35game.so

Run `./build/bros35` from the repo root: with `extracted/` in the starting folder it uses that folder for everything
(dev mode) instead of `~/.local/share/bros35`. `make server` builds `bros35-server` ([server.md](server.md)).

`ARCH` picks the target, separately from the OS: the generated code differs per arch (aarch64 runs the guest's
FP/SIMD as inline asm, like Apple Silicon; x86-64 lowers it to C with `-march=x86-64-v3`, like Windows). `make gen`
passes the matching `--simd`. A cross build (`ARCH=aarch64` on an x86-64 machine, `SYSROOT=<arm64 root filesystem>`)
keeps its own `generated-aarch64/` and `build/aarch64/`. Distributions that name shaderc's library
`libshaderc_shared.so` need `SHADERC=-lshaderc_shared`.

## AppImages
Needs podman, and for aarch64 QEMU user emulation with binfmt (`sudo apt install podman qemu-user qemu-user-binfmt`).

    make appimage                # this machine's arch -> build/dist/bros35-<version>-linux-<arch>.AppImage
    make appimage ARCH=aarch64   # cross-compiled from x86-64
    make appimages               # both

Everything is built in Ubuntu 22.04 containers (`tools/linux/Containerfile`), so the result runs on glibc 2.35+:
SDL3, an LGPL-only FFmpeg (only the movie codecs, as on Windows / macOS), and shaderc from pinned sources
(`tools/linux/build_deps.sh`), then the game against them (`tools/linux/package.sh`). The game code generator helper
(`tools/linux/gen_helper.sh`, PyInstaller) is frozen in a container of its own arch. No game code goes in: the start
screen's setup generates and compiles it on the player's machine (`primegen`, `zig cc`). From Windows, the same works
inside WSL2 (Ubuntu with `podman` installed; build from a copy of the checkout on the WSL file system, not under
`/mnt`).

The AppImage holds `bros35`, `primegen/`, `zig/`, the start screen fonts and the bundled libraries (SDL3, FFmpeg,
shaderc). Not bundled: glibc, libstdc++, the Vulkan loader and the GPU drivers (always the system's). No game files.

## Differences from macOS / Windows
- Platform layer `runtime/platform/linux.c`: like macOS, the guest window (0x70_0000_0000..0x73_2000_0000) is one
  read/write mapping (`MAP_NORESERVE`), crashes are caught with `sigaction` on an alternate stack.
- The HLE / service / reset tables are ELF sections found through the linker's `__start_` / `__stop_` symbols.
- Renderer: the Windows Vulkan backend unchanged. Where `/dev/udmabuf` is usable, the guest heap is a memfd imported
  as dma-bufs and page write tracking is userfaultfd's asynchronous write protection read with PAGEMAP_SCAN (Linux
  6.7+; Windows: `MEM_WRITE_WATCH`); otherwise the heap is a host-pointer import with no write tracking.
  `LARECOMP_NO_DMABUF=1` / `LARECOMP_NO_WRITE_WATCH=1` turn them off.
- Pages: 4K and 16K kernels (Asahi) work; 64K-page kernels (some ARM servers) are not supported.
