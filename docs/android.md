# bros35 on Android (experimental)

**Status:** the Android build (arm64-v8a; Vulkan 1.3, so Android 13+ in practice) is part of each release as
`bros35-<version>-android.apk`. It has been played on one phone, a Galaxy S23+ (Snapdragon 8 Gen 2, Adreno 740): 60 fps
at the screen's own 2340x1080 in the menus, the courses and a 35-player bot battle, with a longer frame (20-40 ms) now
and then. Other phones and graphics chips are untried; if yours doesn't start, the log says why.

What's there: the runtime as `libmain.so` in an APK (SDL3's Java activity around it), with SDL3, FFmpeg and shaderc
built for Android. What isn't: the start screen's setup (it builds the game code with zig, which a phone can't run) -
the game code library is built on a computer for now and copied over with the game files.

35-Player Battle works there as on a computer, on a bros35 server and against bots. (Not in the releases up to v1.0.4:
their APK could make no connections, not even to the bots' server inside the app.) There is no OpenSSL in the APK:
nothing bros35 connects to uses TLS (`runtime/services/ssl.c`).

## Controls

- **The game's menus take taps**: a menu entry, a course, a start item, an icon, a page tab or a button prompt at the
  bottom (hold the ones that want holding). Lists scroll by dragging.
- **In a course** there are on-screen buttons: a pad to move with, Jump, Run (it stays held while the thumb rolls on to
  Jump), the ? block for the item roulette, and Pause. In a battle, a tap on the cross at the top picks who your enemies
  go to. They go away while a controller or keyboard is used and come back with a touch; the Controls page of the
  settings turns them off.
- **The round button at the top left** opens the port's settings; Android's Back closes them.
- A controller works as on a computer.

## Building (Windows: MSYS2 UCRT64 shell; macOS / Linux: a terminal)

With **Android Studio** (2026.2 or newer): in its SDK Manager, install Android SDK Platform 35 and, under SDK Tools,
NDK (Side by side) 30. The scripts use its SDK, NDK and JDK (`tools/android/env.sh`; `ANDROID_HOME` / `JAVA_HOME`
pick others):

    tools/android/build_deps.sh          # SDL3, shaderc, FFmpeg for arm64-v8a  (build/android/deps)
    tools/android/apk.sh                 # -> build/android/bros35-<version>-android.apk  (no game code)

`apk.sh` builds the runtime (`libmain.so`), stages it with the libraries and assets in `build/android`, and runs
Gradle (`android/gradlew`). After it has run once, `android/` also opens as a project in Android Studio: Build >
Generate App Bundles or APKs > Build APK(s) packages the staged libraries again, and Run installs it on a device or
emulator. Rebuild the native code with `apk.sh` (Android Studio doesn't compile it). The version comes from the PC
builds' (`runtime/ui/launcher.mm`).

Without Android Studio, everything can go under `build/android` instead (nothing system-wide, about 5 GB): run
`tools/android/setup_sdk.sh` first (JDK 21, the SDK command-line tools, platform 35, NDK 30; `--emulator`: also the
emulator, below), then the two commands above.

The game code, from your own game files as `extracted/exefs` in the checkout (the AArch64 generator mode, as on Linux
aarch64 and macOS, but for Android's guest window at `0x10_0000_0000` - below):

    make PLATFORM=android gen                                  # main, sdk, subsdk0 -> generated-android/
    make PLATFORM=android build/android/build/bros35game.so    # (+ .id)

(It needs the Python tools as for the PC builds: `tools/venv` with capstone, unicorn and lz4.)

## Running

On a device with USB debugging on, or in the emulator:

    tools/android/deploy.sh [game folder] --log

installs the APK, copies the game code library and the game files (`exefs`, `romfs`) into the app's folder on the
shared storage (`/sdcard/Android/data/io.github.bros35/files`, the data root: saves, settings and the `logs` folder
live there too), starts the game, and after a minute saves the newest log as `bros35.log` and `logcat.txt` next to
the script. The game folder defaults to this checkout's `private/game`, else the macOS / Linux version's own
`extracted/`.

## The emulator on an Apple Silicon Mac

The arm64 system image runs natively there, so this is the real APK as on a phone - except the GPU: Vulkan goes
through the emulator to the Mac's MoltenVK, with whatever features that passes on (the renderer wants Vulkan 1.3).

    tools/android/setup_sdk.sh --emulator   # + emulator, Android 15 arm64 image, virtual device "bros35"
    tools/android/emulator.sh               # starts it, waits for the boot
    tools/android/deploy.sh --log

Or with Android Studio: Device Manager -> a Pixel 8, Android 15 (API 35) **arm64-v8a** image, Show Advanced Settings:
RAM 8192 MB, internal storage 32 GB, graphics Hardware; start it, then `deploy.sh --log` (it finds Android Studio's
adb in `~/Library/Android/sdk`).

The keyboard works as on the PC (the emulator passes it through); a controller usually doesn't reach the emulator.

## What the first runs will tell

- **The guest address range**: the game's memory is a fixed window, at `0x10_0000_0000` on Android (`0x70_0000_0000`
  on a computer), because a phone with a 39-bit address space (512 GB) has its system libraries all through
  `0x70_0000_0000` before the app starts. On a PC the program re-executes itself until it gets its window; an Android
  app can't, so if something already sits there the log says `FATAL: guest address range ... is not free` with what
  holds it (`[guest] taken:` lines).
- **Vulkan**: `[vk]` lines name the device and what it lacks (the emulator's, then each phone's driver).
- **Crashes**: `logcat.txt` has the native backtrace; `build/android/build/libmain.so` and `bros35game.so` keep their
  symbols for `ndk-stack` / `llvm-addr2line`.
