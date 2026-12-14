# Development, architecture and testing

`scc-online` follows the [`sccmods/scc-hello`](https://github.com/sccmods/scc-hello) template so releases integrate directly with **SCC Mod Manager**.

## Architecture

- **ASI lifecycle ([dllmain.cpp](../src/dllmain.cpp)):** Pins the module, exports `InitializeASI` (for Ultimate ASI Loader with `DontLoadFromDllMain=1`) and `ConvictionReload` (for live settings reload), writes logs to `scripts\.log\<Stem>.log`, and detects the running game build (`Retail 1.04`, `Ubisoft Connect 2015`, `Steam`, or `Unknown`).
- **Winsock transport ([winsock_hook.cpp](../src/net/winsock_hook.cpp), [raw_ws2.cpp](../src/net/raw_ws2.cpp)):** Hooks `ws2_32.dll` exports via statically linked MinHook 1.3.4 instead of patching the game executable’s IAT. This avoids `Conviction.Guard` clashes with `ConvictionLAN` and guarantees `Conviction.Sync`’s exe IAT hooks inspect `(192.0.2.1, 9103)` before packets are routed to the loopback proxy. All internal sockets call the saved MinHook trampolines (`raw_ws2::*`) directly.
- **3-channel framed UDP bridge ([bridge.hpp](../src/net/bridge.hpp), [session.cpp](../src/net/session.cpp)):** Multiplexes three fixed local channels over one external UDP socket (`ECH2` + tag + 8-byte challenge token):
  - `'D'` — Discovery (`UDP 46000`)
  - `'G'` — Gameplay (`UDP 9103`)
  - `'S'` — `Conviction.Sync` (auto-detected from `Conviction.Sync.ini`, default `UDP 9113`), including lazy socket discovery when `Conviction.Sync` loaded and bound port `9113` before `SCCOnline.asi`.
- **Native Flash menu ([native.cpp](../src/menu/native.cpp)):** Integrates **Find Game**, **Invite Friend**, **Join with Code**, **Direct Play**, **Local Play**, **Status**, and **Disconnect** while preserving **Split Screen** (ID `2`) whenever `ConvictionSplitscreen.asi` is present. Does not hook startup movies or `ResetPressStart` (owned by `ConvictionSystem`).

## Build on Windows (MSVC — matches release CI)

Requires Visual Studio 2022+ with the x86 C++ toolset, Python 3, and `pip install blake3`:

```cmd
build.bat
tests\run.bat
```

Outputs `out\SCCOnline.asi`, `out\release\SCCOnline.zip`, and `out\release\mods.json`.

## Build and test on Linux (MinGW-w64 + Wine)

```sh
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake -DCMAKE_BUILD_TYPE=Release -DSCCONLINE_TESTS=ON
cmake --build build
python3 tests/package.py build
xvfb-run -a python3 tests/integration.py build --keys
python3 tests/playtest.py
```

For repeated AMD/Intel runs, see the [paired playtest guide](playtest.md). The controller can drive the PE32 fixtures or separate game installs over SSH and stream the logs to one machine.

Optional local Noray / nohub integration tests:

```sh
xvfb-run -a python3 tests/integration.py build --keys --noray /path/to/noray --nohub /path/to/nohub/nohub
```

## Releasing

1. Update `VERSION` (e.g. `0.2.0` or `0.2.1-rc.1`) and add release notes in `docs/releases/v<VERSION>.md`.
2. Push to `main`. The [Release workflow](../.github/workflows/release.yml) builds with MSVC, runs `tests\run.bat`, generates `mods.json` with a BLAKE3 hash, and publishes `v<VERSION>` with `SCCOnline.zip` and `mods.json`.
