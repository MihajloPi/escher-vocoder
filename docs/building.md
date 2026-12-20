# Building

Everything is built with CMake: the library, the `escher` command-line tool, the
desktop app and the self-test. This guide has the steps for each system, the
options, what comes out where, offline builds, and the Python tools.

- [What you need](#what-you-need)
- [Build and test](#build-and-test)
- [Windows](#windows)
- [macOS](#macos)
- [Linux](#linux)
- [Options](#options)
- [What is built](#what-is-built)
- [Installing](#installing)
- [Building offline](#building-offline)
- [Using the library from another CMake project](#using-the-library-from-another-cmake-project)
- [The Mac app](#the-mac-app)
- [Continuous integration](#continuous-integration)
- [Python tools](#python-tools)

## What you need

| | Library and tool | Desktop app as well |
|---|---|---|
| CMake | 3.20 or later | 3.20 or later |
| Compiler | any C99 compiler | and a C++17 compiler: Visual Studio 2019 16.8 or later, GCC 9, Clang 10, Xcode 12 |
| Libraries | none | Linux: X11 and OpenGL headers. GLFW, Dear ImGui and miniaudio are downloaded by CMake |
| Network | none | at the first configure, about 5 MB from GitHub |

## Build and test

From the top of the repository:

```sh
cmake -B build
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The build type is Release unless you choose another (`-DCMAKE_BUILD_TYPE=Debug`, or
`--config Debug` with Visual Studio and Xcode). The library is built with full
optimisation and fast maths in every configuration, because the networks are
several times slower without it; only your own code is affected by Debug.

`ctest` runs the self-test: 10 seconds of a voice through the transmitter, a
simulated link at 43 dB-Hz and the receiver, with no window and no sound card. It
passes if the receiver locks, reads the callsign and grid that were sent, and gives
speech:

```
self-test: 1 Low voiced man, 43 dB-Hz, +0 Hz, Steady, from I/Q, 10 s
 1.0 s: locked     43.0 dB-Hz     +0 Hz
 2.0 s: locked     43.1 dB-Hz     -0 Hz  W1AW  FN31PR
 ...
2.5x real time (transmitter, two radio links and receiver); speech level 0.037 rms; heard "W1AW  FN31PR", sent "W1AW  FN31PR": PASS
```

## Windows

**With Visual Studio** (2019 16.8 or later, "Desktop development with C++"), from a
*Developer PowerShell* or *Developer Command Prompt*:

```bat
cmake -B build
cmake --build build --config Release
ctest --test-dir build -C Release
build\escher-desktop.exe
```

CMake makes a Visual Studio solution (`build\escher.sln`) that you can also open in the
IDE. Visual Studio's own CMake support (*File → Open → Folder*) works as well.

**With MinGW-w64** (MSYS2's UCRT64 shell, or w64devkit) and Ninja:

```sh
cmake -B build -G Ninja
cmake --build build
```

The desktop app is a Windows program: it opens no console. `--selftest` and `--help`
still print when run from a terminal. Its icon, version information and manifest (UTF-8
file names, sharp text on high-DPI screens) come from `desktop/escher.rc`.

## macOS

Install Xcode or just its command-line tools (`xcode-select --install`), and CMake
(`brew install cmake`, or the installer from cmake.org):

```sh
cmake -B build
cmake --build build --parallel
ctest --test-dir build
open build/EscherDesktop.app
```

The app bundle gets its icon (made from `docs/icon.png` with `sips` and `iconutil`),
its `Info.plist` (from `desktop/Info.plist.in`, with the microphone permission text),
the weights, fonts and voices in `Contents/Resources`. On Apple Silicon the linker
signs it ad hoc, which is enough to run it on the computer that built it. To give it to others,
sign it with your Developer ID and notarize it. `-G Xcode` makes an Xcode project.

## Linux

```sh
# Debian, Ubuntu
sudo apt install build-essential cmake xorg-dev libgl1-mesa-dev
# Fedora
sudo dnf install gcc-c++ cmake libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel mesa-libGL-devel
# Arch
sudo pacman -S base-devel cmake libx11 libxrandr libxinerama libxcursor libxi mesa

cmake -B build
cmake --build build --parallel
ctest --test-dir build
./build/escher-desktop
```

The app is built for X11 and runs on Wayland desktops through XWayland. With
`-DESCHER_GLFW_WAYLAND=ON` GLFW is built with Wayland as well (then also install the
Wayland and xkbcommon development packages and `wayland-protocols`). Sound goes through
PulseAudio, PipeWire (its PulseAudio service) or ALSA, whichever is there; miniaudio
loads them when the program starts, so no development packages are needed for sound.
The file dialog runs `zenity`, `kdialog` or `qarma` if one is installed.

## Options

| Option | Default | |
|---|---|---|
| `ESCHER_BUILD_CLI` | ON | the `escher` command-line tool |
| `ESCHER_BUILD_DESKTOP` | ON | the desktop app; needs C++ and downloads its libraries |
| `ESCHER_SHARED` | OFF | also a shared library, `escher_sim`, with the library and the simulated link |
| `ESCHER_INSTALL` | ON | install the library, headers, weights, CMake package and `escher.pc` |
| `ESCHER_GLFW_WAYLAND` | OFF | Linux: GLFW with Wayland as well as X11 |
| `BUILD_TESTING` | ON | the self-test (needs the desktop app) |

The defaults are for building Escher on its own. When another project includes it
(`add_subdirectory`, FetchContent), the tool, the desktop app, installing and the tests
are off unless that project turns them on ([library.md](library.md)).

For example, the library and the tool alone, with nothing downloaded and no C++:

```sh
cmake -B build -DESCHER_BUILD_DESKTOP=OFF
```

## What is built

The programs and the shared library go to `build/` with every generator; the static
libraries go to `build/`, or with Visual Studio and Xcode to `build/Release/` (or the
configuration's name):

| Target | File | |
|---|---|---|
| `escher` | `libescher.a` / `escher.lib` | the library |
| `radiosim` | `libradiosim.a` / `radiosim.lib` | the simulated radio link and ordinary FM |
| `escher_cli` | `escher` / `escher.exe` | the command-line tool ([command_line.md](command_line.md)) |
| `escher_desktop` | `escher-desktop` / `escher-desktop.exe` / `EscherDesktop.app` | the desktop app ([desktop_app.md](desktop_app.md)) |
| `escher_shared` | `libescher_sim.so` / `.dylib` / `escher_sim.dll` | with `ESCHER_SHARED` |

On Windows and Linux the build also copies `escher.bin`, the two fonts and
`voices/` next to the desktop app, so it runs from `build/` as it is.

## Installing

```sh
cmake --install build --config Release --prefix /path/to/escher
```

| | Windows | macOS | Linux |
|---|---|---|---|
| Tool | `bin\escher.exe` | `bin/escher` | `bin/escher` |
| Desktop app | `bin\escher-desktop.exe` | `EscherDesktop.app` | `bin/escher-desktop` |
| Weights, fonts, voices | next to it in `bin\` | inside the app | `share/escher/` |
| Launcher, icon | | | `share/applications/escher.desktop`, `share/icons/hicolor/1024x1024/apps/escher.png` |
| Library, headers | `lib\escher.lib`, `include\escher.h` | `lib/libescher.a`, `include/escher.h` | the same |
| CMake package, pkg-config | `lib\cmake\escher\`, `lib\pkgconfig\escher.pc` | the same, with `/` | the same |
| Library's weights | `share\escher\escher.bin` | `share/escher/escher.bin` | `share/escher/escher.bin` |

On Windows the installed folder can be zipped and copied as it is. On Linux, install
to `/usr/local` (the default prefix) or `~/.local` to get the menu entry.

## Building offline

The desktop app's three libraries are downloaded at the first configure, each checked
against a SHA-256 hash:

| Library | Version | |
|---|---|---|
| [GLFW](https://www.glfw.org) | 3.4 | window, input, OpenGL context |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.91.9b, docking branch | the user interface, docking, panels in their own windows |
| [miniaudio](https://miniaud.io) | 0.11.21 | sound in and out; reading WAV, FLAC and MP3 |

Without network access, unpack them somewhere and point CMake at them:

```sh
cmake -B build -DFETCHCONTENT_SOURCE_DIR_GLFW=/src/glfw-3.4 \
               -DFETCHCONTENT_SOURCE_DIR_IMGUI=/src/imgui-1.91.9b-docking \
               -DFETCHCONTENT_SOURCE_DIR_MINIAUDIO=/src/miniaudio-0.11.21
```

The URLs are in `desktop/CMakeLists.txt`. After the first configure the copies in
`build/_deps` are used; `-DFETCHCONTENT_FULLY_DISCONNECTED=ON` makes sure nothing is
fetched again.

## Using the library from another CMake project

```cmake
add_subdirectory(third_party/escher-vocoder)             # builds only the library
target_link_libraries(my_program PRIVATE escher::escher)  # and escher::radiosim, to simulate
```

The `escher::escher` target carries its include folder and the maths library;
`ESCHER_WEIGHTS_FILE` is the path of the weights, to ship with your program.
FetchContent, `find_package(escher)` after installing, pkg-config, building without
CMake, and other languages: [library.md](library.md).

## The Mac app

The SwiftUI app in `app/` is built by its own script, which builds the library with
CMake (library only: nothing is downloaded) and then the app with `swiftc`:

```sh
app/build.sh weights/escher.bin             # -> build/Escher.app
app/build.sh weights/escher.bin my.wav      # with my.wav as "Sample"
app/build.sh                                # again, with the weights of the last build
```

It needs Xcode's command-line tools and CMake, and runs on macOS 13 or later.

## Continuous integration

`.github/workflows/build.yml` builds on Ubuntu, macOS and Windows on every push and pull
request, runs the self-test, installs, and keeps the installed result of each as a
downloadable artifact (`escher-Linux`, `escher-macOS`, `escher-Windows`).

## Python tools

The scripts in `tools/` made the numbers, graphs and samples in the README. They load
the C library through `ctypes`, compiling it themselves with `cc` (so they need a C
compiler called `cc` on the path: Linux and macOS as they come; on Windows, MSYS2 or
WSL). Run them from the top folder of the repository.

| Script | Makes | Needs |
|---|---|---|
| `tools/make_demo.py OUT_DIR WEIGHTS CN0 VOICE.wav...` | for each voice: the original, ordinary FM and Escher at CN0 dB-Hz, lined up, as WAV; PESQ of each if `pesq` is installed | numpy; pesq optional |
| `tools/quality.py WEIGHTS OUT_DIR VOICE.wav...` | PESQ against signal strength for Escher (I/Q and FM radio audio) and FM (5 and 2.5 kHz): `quality.json`, `quality.png`, and the transmitted spectrum `spectrum.png`, with bandwidth and adjacent channel power printed | numpy, scipy, pesq, matplotlib |
| `tools/gain.py OUT_DIR VOICE.wav...` | how many dB Escher gains over FM: narrowband PESQ and STOI against strength, and the strength each needs for the same score; `gain.json` | numpy, scipy, pesq |
| `tools/icon.py OUT.png` | the icon | numpy, Pillow |

The voices must be 16 kHz mono 16-bit WAV, like those in `app/voices`. For example:

```sh
python -m pip install numpy scipy pesq matplotlib
python -B tools/make_demo.py samples weights/escher.bin 37 app/voices/*.wav
python -B tools/quality.py weights/escher.bin samples app/voices/*.wav
```

`quality.py` and `gain.py` run every voice at every level, eight at a time; with the
README's 10 speakers that takes a while.
