# Escher as a library

Escher is a small C library: one source file to compile, one header, and a weights
file to load at run time. This guide is about getting it into your program, in
whatever way your project is built: CMake (as a subfolder, downloaded, or
installed), pkg-config, a bare compiler command, Visual Studio, C++, or another
language through the shared library. Every recipe here was built and run.

What to *do* with it once it is in, the functions, the rules and complete transmit
and receive loops, is in [using_escher.md](using_escher.md).

- [What you get](#what-you-get)
- [Which way in](#which-way-in)
- [A first program](#a-first-program)
- [CMake: as a subfolder](#cmake-as-a-subfolder)
- [CMake: downloaded with FetchContent](#cmake-downloaded-with-fetchcontent)
- [CMake: what a project that uses Escher gets](#cmake-what-a-project-that-uses-escher-gets)
- [Installing it, and find_package](#installing-it-and-find_package)
- [pkg-config: Make, Meson, Autotools](#pkg-config-make-meson-autotools)
- [Without a build system](#without-a-build-system)
- [In a Visual Studio project](#in-a-visual-studio-project)
- [From C++](#from-c)
- [The shared library, for other languages](#the-shared-library-for-other-languages)
- [From Python](#from-python)
- [Shipping the weights](#shipping-the-weights)
- [Versions](#versions)
- [Troubleshooting](#troubleshooting)

## What you get

| | |
|---|---|
| Source | `src/escher.c` (it includes `src/rx.inc`, `src/audio.inc`, `src/ident.inc`) |
| Header | `include/escher.h`: plain C, usable from C++ as it is |
| Language | C99 |
| Depends on | the C library and its maths library (`-lm`), nothing else |
| Weights | `weights/escher.bin`, 16.9 MB, or `weights/escher_lite.bin` (Escher Lite), 4.6 MB, loaded by `EscherOpen` at run time |
| Memory | about 69 MB per open handle (`Escher`), 21 MB with Escher Lite |
| Start-up | `EscherOpen` takes about 0.1 s |
| Speed | receiving 7× faster than real time and transmitting 11× on a 2018 desktop CPU, one core; Escher Lite 16× and 90× |
| Machines | any with little-endian floats (x86, x86-64, ARM, ARM64), as the weights are read as they are stored. Windows, macOS and Linux are built and tested by the CI |
| Licence | MIT, the weights included ([LICENSE](../LICENSE)) |

Alongside, and not part of the library: `src/radiosim.c` and `include/radiosim.h`, the
simulated radio link and ordinary FM that the desktop app and the tools use. Take it
if you want to test your program against fading, noise and mistuning.

## Which way in

| Your project | Use | |
|---|---|---|
| CMake, with Escher in your source tree (a copy or a git submodule) | `add_subdirectory` | [→](#cmake-as-a-subfolder) |
| CMake, with Escher downloaded at configure time | `FetchContent` | [→](#cmake-downloaded-with-fetchcontent) |
| CMake, with Escher installed on the machine | `find_package(escher)` | [→](#installing-it-and-find_package) |
| Make, Meson, Autotools, … | pkg-config | [→](#pkg-config-make-meson-autotools) |
| Anything else | compile `escher.c` with your sources | [→](#without-a-build-system) |
| Python, C#, Rust, Go, Java, … | the shared library, `escher_sim` | [→](#the-shared-library-for-other-languages) |

Whichever way: **`escher.c` must be compiled optimised, with fast maths, even in
debug builds** (the CMake targets see to it themselves), and **the program needs the
weights file at run time**.

## A first program

This program is used in every recipe below. It takes speech, transmits it, sends it
through a noisy link at 40 dB-Hz, receives it, and writes what it heard; it reports
the lock and the callsign as they come, and returns 0 if the callsign came through.

`hello_escher.c`:

```c
/* Speech -> Escher's transmitter -> a noisy radio link -> Escher's receiver -> speech.
 * usage: hello_escher WEIGHTS [speech.f32]   (16 kHz mono float; without it, a hum)
 * Writes heard.f32, 16 kHz mono float. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "escher.h"

static float gauss(void) {                        /* a normal random number */
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return (float)(sqrt(-2 * log(u)) * cos(6.283185307 * v));
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: hello_escher WEIGHTS [speech.f32]\n"); return 1; }
    Escher *e = EscherOpen(argv[1]);
    if (!e) { fprintf(stderr, "cannot load %s\n", argv[1]); return 1; }

    /* 1. Speech: from a file, or 6 seconds of a 120 Hz hum. */
    int n = 6 * kEscherSpeechRate;
    float *speech = malloc(sizeof(float) * n);
    FILE *f = argc > 2 ? fopen(argv[2], "rb") : NULL;
    if (f) { n = (int)fread(speech, sizeof(float), n, f); fclose(f); }
    else for (int i = 0; i < n; i++) {
        float s = 0;
        for (int h = 1; h <= 20; h++) s += sinf(6.2831853f * 120 * h * i / kEscherSpeechRate) / h;
        speech[i] = 0.05f * s;
    }

    /* 2. Transmit: deviation in Hz at 24 kHz, in 30 ms frames, then the end. */
    float *dev = malloc(sizeof(float) * (3 * n / 2 + 720 + kEscherTxEndMax));
    int m = 0;
    EscherTxReset(e);
    EscherTxSetId(e, "W1AW", "FN31");
    for (int i = 0; i + kEscherSpeechFrame <= n; i += kEscherSpeechFrame)
        m += EscherTx(e, speech + i, kEscherSpeechFrame, dev + m);
    m += EscherTxEnd(e, dev + m);

    /* 3. The radio link: FM to I/Q, after half a second of nothing, plus noise
     *    for 40 dB-Hz (C/N0): signal power 1, noise 24000 / 10^4 in all. */
    int lead = kEscherSignalRate / 2, pairs = lead + m;
    float *iq = calloc(2 * (size_t)pairs, sizeof(float));
    double phase = 0;
    EscherFm(dev, m, &phase, iq + 2 * lead);
    float sd = sqrtf(kEscherSignalRate / 1e4f / 2);
    for (int i = 0; i < 2 * pairs; i++) iq[i] += sd * gauss();

    /* 4. Receive, 20 ms at a time, as an SDR would hand it over. */
    float *out = malloc(sizeof(float) * ESCHER_RX_MAX_OUT(480));
    FILE *heard = fopen("heard.f32", "wb");
    EscherStatus st, last = {0};
    EscherRxReset(e);
    for (int i = 0; i + 480 <= pairs; i += 480) {
        int k = EscherRx(e, iq + 2 * i, 480, out);
        fwrite(out, sizeof(float), k, heard);
        EscherRxStatus(e, &st);
        if (st.sync != last.sync || strcmp(st.callsign, last.callsign))
            printf("%5.2f s: %s, %.1f dB-Hz, %+.0f Hz %s %s\n", (double)i / kEscherSignalRate,
                   st.sync ? "locked" : "searching", st.cn0_db, st.freq_offset, st.callsign, st.grid);
        last = st;
    }
    fclose(heard);
    EscherClose(e);
    free(speech); free(dev); free(iq); free(out);
    return last.callsign[0] ? 0 : 2;              /* 0 if the callsign came through */
}
```

It prints:

```
 0.74 s: locked, 36.6 dB-Hz, +0 Hz
 2.08 s: locked, 39.9 dB-Hz, +0 Hz W1AW FN31
```

(The first strength is measured on the first few frames only.) Give it real speech
to hear the vocoder: `ffmpeg -i voice.wav -ac 1 -ar 16000 -f f32le speech.f32`, and
`ffmpeg -f f32le -ar 16000 -ac 1 -i heard.f32 heard.wav` to listen
([command_line.md](command_line.md#converting-files)).

## CMake: as a subfolder

Put the repository into your project, for example as a git submodule:

```sh
git submodule add https://github.com/MihajloPi/escher-vocoder.git third_party/escher-vocoder
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.20)
project(hello_escher LANGUAGES C)

add_subdirectory(third_party/escher-vocoder)

add_executable(hello_escher hello_escher.c)
target_link_libraries(hello_escher PRIVATE escher::escher)

# The weights next to the program
add_custom_command(TARGET hello_escher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ESCHER_WEIGHTS_FILE} $<TARGET_FILE_DIR:hello_escher>)
```

```sh
cmake -B build
cmake --build build --config Release
build/hello_escher build/escher.bin           # Visual Studio: build\Release\hello_escher.exe build\Release\escher.bin
```

As a dependency it builds only the library: no tool, no desktop app, nothing
downloaded, nothing installed, and it leaves your build type and folders alone
([what it gets](#cmake-what-a-project-that-uses-escher-gets)).

## CMake: downloaded with FetchContent

```cmake
cmake_minimum_required(VERSION 3.20)
project(hello_escher LANGUAGES C)

include(FetchContent)
FetchContent_Declare(escher
    GIT_REPOSITORY https://github.com/MihajloPi/escher-vocoder.git
    GIT_TAG        main             # better: a commit hash
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(escher)

add_executable(hello_escher hello_escher.c)
target_link_libraries(hello_escher PRIVATE escher::escher)
add_custom_command(TARGET hello_escher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ESCHER_WEIGHTS_FILE} $<TARGET_FILE_DIR:hello_escher>)
```

The download is about 21 MB, the weights being most of it. Give `GIT_TAG` a
commit hash, so that the code and the weights you get cannot change under you
([Versions](#versions)); `GIT_SHALLOW` then has to go. To build against a copy you
already have, without downloading:

```sh
cmake -B build -DFETCHCONTENT_SOURCE_DIR_ESCHER=/path/to/escher-vocoder
```

## CMake: what a project that uses Escher gets

**Targets:**

| Target | |
|---|---|
| `escher::escher` | the library (static). Carries its include folder and the maths library |
| `escher::radiosim` | the simulated radio link and ordinary FM (static), `#include "radiosim.h"` |
| `escher::escher_sim` | both as one shared library, with `ESCHER_SHARED=ON` |

(The plain names `escher`, `radiosim` and `escher_shared` work too; the `escher::`
names work the same whether Escher came by `add_subdirectory`, FetchContent or
`find_package`.)

**Variable:** `ESCHER_WEIGHTS_FILE`, the full path of `escher.bin`.

**Options**, which you can set before `add_subdirectory` or
`FetchContent_MakeAvailable`, with `set(... CACHE BOOL "" FORCE)` or on the command line:

| Option | As a dependency | On its own |
|---|---|---|
| `ESCHER_BUILD_CLI` | OFF | ON |
| `ESCHER_BUILD_DESKTOP` | OFF | ON |
| `ESCHER_SHARED` | OFF | OFF |
| `ESCHER_INSTALL` | OFF | ON |

With `ESCHER_INSTALL` on, your project's `cmake --install` installs Escher's library,
headers and weights along with your own files.

**Compiler flags.** The library's targets are compiled with `-O3 -ffast-math`
(Visual Studio: `/O2 /fp:fast`) in every configuration, also when your project is
built as Debug: without optimisation the receiver cannot keep up with real time. This
applies to Escher's own files only. With Visual Studio, the run-time checks (`/RTC1`),
which cannot be combined with `/O2`, are taken out of the C flags of Escher's folder,
not of yours. The code is built position-independent, so the static library can also
go into a shared library of yours.

## Installing it, and find_package

Build and install the library alone:

```sh
cmake -B build -DESCHER_BUILD_DESKTOP=OFF -DESCHER_BUILD_CLI=OFF
cmake --build build --config Release
cmake --install build --config Release --prefix /usr/local       # or any folder
```

This installs:

| | |
|---|---|
| `lib/libescher.a` (`lib\escher.lib`), `lib/libradiosim.a` (`lib\radiosim.lib`) | the libraries |
| `include/escher.h`, `include/radiosim.h` | the headers |
| `share/escher/escher.bin` | the weights |
| `lib/cmake/escher/` | the CMake package |
| `lib/pkgconfig/escher.pc` | for pkg-config |

and with `-DESCHER_SHARED=ON` also the shared library: `lib/libescher_sim.so` (Linux),
`lib/libescher_sim.dylib` (macOS), `bin\escher_sim.dll` with `lib\escher_sim.lib`
(Windows; with MinGW, `libescher_sim.dll` and `libescher_sim.dll.a`). On Linux,
`lib` may be `lib64` or `lib/x86_64-linux-gnu`, as the system has it.

Then, in your project:

```cmake
cmake_minimum_required(VERSION 3.20)
project(hello_escher LANGUAGES C)

find_package(escher 0.1 REQUIRED)

add_executable(hello_escher hello_escher.c)
target_link_libraries(hello_escher PRIVATE escher::escher)
target_compile_definitions(hello_escher PRIVATE ESCHER_WEIGHTS="${ESCHER_WEIGHTS_FILE}")
```

Here the installed weights' path is built into the program as `ESCHER_WEIGHTS`, to
give to `EscherOpen`. If Escher is not installed where CMake looks by itself, tell it
where: `cmake -B build -DCMAKE_PREFIX_PATH=/path/to/escher`.

`find_package(escher 0.1)` accepts any 0.1.x and refuses any other version
([Versions](#versions)).

## pkg-config: Make, Meson, Autotools

The installed `escher.pc` gives the flags, and the weights' path as the variable
`weights`. It finds the prefix from where it is itself, so the installation can be
moved.

```sh
export PKG_CONFIG_PATH=/path/to/escher/lib/pkgconfig      # if not in a standard place
pkg-config --cflags --libs escher         # -I/path/to/escher/include -L/path/to/escher/lib -lescher -lm
pkg-config --variable=weights escher      # /path/to/escher/share/escher/escher.bin

cc -O2 hello_escher.c $(pkg-config --cflags --libs escher) -o hello_escher
./hello_escher "$(pkg-config --variable=weights escher)"
```

A `Makefile`:

```make
CFLAGS  += -O2 $(shell pkg-config --cflags escher)
LDLIBS  += $(shell pkg-config --libs escher)
WEIGHTS := $(shell pkg-config --variable=weights escher)

hello_escher: hello_escher.c
run: hello_escher
	./hello_escher $(WEIGHTS)
```

Meson: `dependency('escher')`.

## Without a build system

Compile `escher.c` with the flags it needs, your own code with yours, and link:

```sh
# GCC or Clang
cc -O3 -ffast-math -std=c99 -Iescher-vocoder/include -c escher-vocoder/src/escher.c -o escher.o
cc -O2 -Iescher-vocoder/include hello_escher.c escher.o -lm -o hello_escher
./hello_escher escher-vocoder/weights/escher.bin
```

```bat
rem Visual Studio (Developer Command Prompt)
cl /nologo /O2 /fp:fast /Drestrict=__restrict /D_CRT_SECURE_NO_WARNINGS /Iescher-vocoder\include /c escher-vocoder\src\escher.c
cl /nologo /O2 /Iescher-vocoder\include hello_escher.c escher.obj
hello_escher escher-vocoder\weights\escher.bin
```

| Flag | Why |
|---|---|
| `-O3` / `/O2` | the networks are several times slower without it |
| `-ffast-math` / `/fp:fast` | lets the compiler vectorise the sums; the results stay within what the model tolerates |
| `-std=c99` | the code is C99 |
| `/Drestrict=__restrict` | Visual Studio's C compiler knows `restrict` only as `__restrict` |
| `-lm` | the maths library (not needed on Windows and macOS, harmless elsewhere) |
| `-march=native` / `/arch:AVX2` | optional: a little faster, but only on machines like the one that built it |

Only `escher.c` is compiled. The three `.inc` files must be next to it; the header can
be anywhere on the include path.

## In a Visual Studio project

To add Escher to an existing `.vcxproj` without CMake:

1. Add `src\escher.c` and `include\escher.h` to the project (the `.inc` files stay
   next to `escher.c`, they need not be in the project).
2. Add the `include` folder to *C/C++ → General → Additional Include Directories*.
3. Right-click `escher.c` → *Properties*, *All Configurations*, and set for this file:
   - *C/C++ → Optimization → Optimization*: **Maximum Optimization (Favor Speed) (/O2)**
   - *C/C++ → Code Generation → Floating Point Model*: **Fast (/fp:fast)**
   - *C/C++ → Code Generation → Basic Runtime Checks*: **Default** (Debug sets
     `/RTC1`, which cannot be combined with `/O2`)
   - *C/C++ → Preprocessor → Preprocessor Definitions*: add `restrict=__restrict`
4. From C++ files, `#include "escher.h"` as it is.

## From C++

`escher.h` has `extern "C"` guards; nothing else is needed. A `std::unique_ptr` closes
the handle for you:

```cpp
#include "escher.h"
#include <cstdio>
#include <memory>
#include <vector>

struct EscherCloser { void operator()(Escher *e) const { EscherClose(e); } };
using Escher = std::unique_ptr<Escher, EscherCloser>;

int main(int, char **argv) {
    Escher e(EscherOpen(argv[1]));
    if (!e) return 1;
    std::vector<float> speech(kEscherSpeechFrame, 0.0f), dev(3 * kEscherSpeechFrame / 2 + 720);
    EscherTxReset(e.get());
    int n = EscherTx(e.get(), speech.data(), (int)speech.size(), dev.data());
    std::printf("%d deviation samples\n", n);           // 720
}
```

The functions throw nothing and keep no hidden global state beyond what the
[rules](using_escher.md#rules) describe. The desktop app (`desktop_app/src/engine.cpp`) is a
complete C++ example with a transmitter, a receiver and audio on separate threads.

## The shared library, for other languages

```sh
cmake -B build -DESCHER_SHARED=ON -DESCHER_BUILD_DESKTOP=OFF
cmake --build build --config Release
```

gives `build/libescher_sim.so` (Linux), `build/libescher_sim.dylib` (macOS) or
`build\escher_sim.dll` (Windows; MinGW: `libescher_sim.dll`). It holds the library and
the simulated radio link, and exports every function of `escher.h` and `radiosim.h`
under its C name, with the platform's ordinary C calling convention. Load it with your
language's foreign-function interface.

The types you need:

| C | Meaning | Python ctypes | C# | Rust |
|---|---|---|---|---|
| `Escher *` | an opaque handle | `c_void_p` | `IntPtr` | `*mut c_void` |
| `const char *` | a path, callsign or grid, NUL-terminated | `c_char_p` | `string` (ANSI) | `*const c_char` |
| `float *` | an array of 32-bit floats | `ndpointer(float32)` | `float[]` | `*mut f32` |
| `double *` | one 64-bit float, kept by you (`EscherFm`'s phase) | `POINTER(c_double)` | `ref double` | `*mut f64` |
| `int` | 32 bits | `c_int` | `int` | `i32` |

`EscherStatus` is 40 bytes, with no padding:

| Offset | Field | Type |
|---|---|---|
| 0 | `sync` | int32: 1 while locked |
| 4 | `blanked` | int32: parts per 1000 removed by the noise blanker |
| 8 | `cn0_db` | float32: C/N0, dB-Hz |
| 12 | `freq_offset` | float32: Hz |
| 16 | `value_snr_db` | float32: dB |
| 20 | `callsign` | 12 bytes, NUL-terminated, "" if none |
| 32 | `grid` | 8 bytes, NUL-terminated |

The caller provides every buffer, with room for what the function may write: see the
sizes in [using_escher.md](using_escher.md#api-reference). Nothing the library
returns has to be freed, except the handle, with `EscherClose`.

## From Python

A complete binding in 70 lines, with numpy: `escher_py.py`.

```python
"""Escher from Python, through the shared library (ESCHER_SHARED=ON)."""
import ctypes, os
import numpy as np

class Status(ctypes.Structure):                   # EscherStatus
    _fields_ = [("sync", ctypes.c_int), ("blanked", ctypes.c_int),
                ("cn0_db", ctypes.c_float), ("freq_offset", ctypes.c_float),
                ("value_snr_db", ctypes.c_float),
                ("callsign", ctypes.c_char * 12), ("grid", ctypes.c_char * 8)]

F = np.ctypeslib.ndpointer(np.float32, flags="C_CONTIGUOUS")

def load(path):
    lib = ctypes.CDLL(path)
    lib.EscherOpen.restype = ctypes.c_void_p
    lib.EscherOpen.argtypes = [ctypes.c_char_p]
    lib.EscherClose.argtypes = [ctypes.c_void_p]
    lib.EscherTxReset.argtypes = [ctypes.c_void_p]
    lib.EscherTxSetId.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
    lib.EscherTx.argtypes = [ctypes.c_void_p, F, ctypes.c_int, F]
    lib.EscherTxEnd.argtypes = [ctypes.c_void_p, F]
    lib.EscherFm.argtypes = [F, ctypes.c_int, ctypes.POINTER(ctypes.c_double), F]
    lib.EscherRxReset.argtypes = [ctypes.c_void_p]
    lib.EscherRx.argtypes = [ctypes.c_void_p, F, ctypes.c_int, F]
    lib.EscherRxAudio.argtypes = [ctypes.c_void_p, F, ctypes.c_int, F]
    lib.EscherRxStatus.argtypes = [ctypes.c_void_p, ctypes.POINTER(Status)]
    return lib

class Escher:
    def __init__(self, lib, weights):
        self.lib = lib
        self.e = lib.EscherOpen(os.fsencode(weights))
        if not self.e:
            raise OSError("cannot load " + weights)

    def close(self):
        if self.e:
            self.lib.EscherClose(self.e)
            self.e = None

    def transmit(self, speech, callsign="", grid=""):
        """16 kHz speech -> the deviation in Hz at 24 kHz, end included."""
        lib, e = self.lib, self.e
        speech = np.ascontiguousarray(speech, np.float32)
        lib.EscherTxReset(e)
        if lib.EscherTxSetId(e, callsign.encode(), grid.encode()):
            raise ValueError("callsign or grid cannot be sent")
        out = np.empty(3 * len(speech) // 2 + 720 + 12 * 720, np.float32)
        n = lib.EscherTx(e, speech, len(speech), out)
        n += lib.EscherTxEnd(e, out[n:])
        return out[:n]

    def receive(self, iq, step=480):
        """I/Q (complex, 24 kHz) -> 16 kHz speech, and the last status."""
        lib, e = self.lib, self.e
        x = np.empty(2 * len(iq), np.float32)
        x[0::2], x[1::2] = iq.real, iq.imag
        out = np.empty(2 * step + 24000, np.float32)        # ESCHER_RX_MAX_OUT(step)
        speech, st = [], Status()
        lib.EscherRxReset(e)
        for i in range(0, len(iq) - step + 1, step):
            n = lib.EscherRx(e, x[2 * i:2 * (i + step)], step, out)
            speech.append(out[:n].copy())
        lib.EscherRxStatus(e, ctypes.byref(st))
        return np.concatenate(speech), st

    def fm(self, deviation):
        """Deviation -> complex I/Q of level 1, as an FM transmitter makes it."""
        deviation = np.ascontiguousarray(deviation, np.float32)
        iq = np.empty(2 * len(deviation), np.float32)
        self.lib.EscherFm(deviation, len(deviation), ctypes.byref(ctypes.c_double(0)), iq)
        return iq[0::2] + 1j * iq[1::2]
```

Using it, a round trip at 37 dB-Hz from a WAV file:

```python
import sys, wave
import numpy as np
from escher_py import load, Escher

lib = load(sys.argv[1])                          # libescher_sim.so / .dylib / escher_sim.dll
esc = Escher(lib, sys.argv[2])                   # escher.bin

with wave.open(sys.argv[3]) as w:                # 16 kHz mono 16-bit
    speech = np.frombuffer(w.readframes(w.getnframes()), np.int16) / 32768

dev = esc.transmit(speech, "W1AW", "FN31")
iq = np.concatenate([np.zeros(12000), esc.fm(dev)])           # half a second of nothing first
rng = np.random.default_rng(1)
sd = np.sqrt(24000 / 10 ** (37 / 10) / 2)                     # 37 dB-Hz
iq = iq + sd * (rng.standard_normal(len(iq)) + 1j * rng.standard_normal(len(iq)))

heard, st = esc.receive(iq)
print("%.1f s of speech, %.1f dB-Hz, %s %s" % (len(heard) / 16000, st.cn0_db,
      st.callsign.decode(), st.grid.decode()))
with wave.open("heard.wav", "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
    w.writeframes((np.clip(heard, -1, 1) * 32767).astype(np.int16).tobytes())
esc.close()
```

```sh
python demo.py build/libescher_sim.so weights/escher.bin desktop_app/voices/2_Polish_man.wav
# 12.8 s of speech, 37.0 dB-Hz, W1AW FN31
```

Give `CDLL` the library's full path. The functions run in C with Python's lock
released (ctypes does this), so a receiver in a Python thread does not hold up the
rest of the program. The [rules](using_escher.md#rules) still apply: one thread per
handle, one receiver per process.

## Shipping the weights

The library does not contain the weights: `EscherOpen` reads them from a file, once,
into memory, and the file is not used again. Transmitter and receiver may
use different sizes: `escher.bin` and `escher_lite.bin` send the same signal.

| Program | Put `escher.bin` |
|---|---|
| Windows | next to the `.exe` |
| macOS app | in the bundle's `Contents/Resources` |
| Linux, installed | `share/<your program>/` (or Escher's own `share/escher/`) |
| Development | point at `weights/escher.bin`, or `ESCHER_WEIGHTS_FILE` from CMake |

`EscherOpen` opens the path with `fopen`. On Windows `fopen` takes the system's
ANSI code page, not UTF-8, so a path with characters outside it fails, unless the
program declares UTF-8 as its code page in its manifest (as the desktop app does,
in `desktop_app/escher.manifest`), or you give a short or ASCII-only path.

`EscherOpen` returns NULL if the file cannot be opened, is not an Escher weights file
of this version, is cut short, or memory runs out. It does not say which; check the
path first.

## Versions

Two kinds of number, which say different things:

- **Who can talk to whom: the signal and the weights.** This is Escher v1.0: signal
  Escher 1, weights 1.0. Stations with the same signal number understand each other;
  a new weights number after the point improves the receiver without breaking that.
  The weights file holds no number: its SHA-256 says which it is (see
  [Weights and compatibility](../README.md#weights-and-compatibility)). Show the
  signal number to your users.
- **The library's own version,** for your build: `project(escher VERSION 0.1.5)` in
  `CMakeLists.txt`, `find_package`'s version check, and `pkg-config --modversion
  escher`. While it is 0.x the API may change between minor versions, so
  `find_package(escher 0.1)` accepts any 0.1.x and nothing else. It says nothing
  about the signal.

So:

- pin a commit (FetchContent `GIT_TAG`, or the submodule's commit);
- keep the weights from the same commit as the code (`EscherOpen` refuses a weights
  file of another format version, but not one trained differently);
- on the air, both ends need the same signal number.

## Troubleshooting

| Problem | Cause, and what to do |
|---|---|
| `EscherOpen` returns NULL | wrong path (relative paths are from the working folder, not the program's), not `escher.bin`, a file from another version, or cut short (a git checkout without the weights: check its size, 16,923,472 bytes, or its SHA-256 against the README) |
| Link errors about `sqrt`, `exp`, `log` | the maths library: add `-lm` (CMake's `escher::escher` does it) |
| `cl : Command line error D8016: '/RTC1' and '/O2' command-line options are incompatible` | you compile `escher.c` yourself in a Debug configuration: set its Basic Runtime Checks to Default ([above](#in-a-visual-studio-project)) |
| The receiver does not keep up with real time | `escher.c` was compiled without optimisation; or it runs on the audio thread ([Real time](using_escher.md#real-time)) |
| `find_package` does not find `escher` | `-DCMAKE_PREFIX_PATH=` the folder you installed to; or the version you asked for is not 0.1.x |
| `Could not find ... escher.pc` | `PKG_CONFIG_PATH=` the installed `lib/pkgconfig` |
| Python: `OSError` or `FileNotFoundError` loading the library | give `CDLL` the full path. On Windows a DLL built with MinGW needs its runtime DLLs too: put them next to it, or `os.add_dll_directory()` their folder (Python does not look in `PATH` for these) |
| `EscherTxSetId` returns −1 | the callsign or grid cannot be packed ([what fits](how_it_works.md#callsign-and-grid)) |
| Crashes or garbage when two threads use Escher | see the [rules](using_escher.md#rules): one handle per thread, and no two receivers running at the same moment |
| Two receivers in one program | give each its own handle and call them in turn from one thread (their output is then exactly what each would give alone), or put the second in another process. Two threads receiving at once share scratch memory and spoil each other |
