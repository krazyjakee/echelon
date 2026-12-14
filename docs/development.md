# Echelon implementation and verification

Target build `C-455_L-340_S-76`, Steam PC. The test harness uses synthetic packets. A successful run verifies the DLL's behavior at the Windows API boundary. It cannot establish that a specific game build uses the same call sequence and packet layout.

[Build](#build-from-linux) · [Run tests](#repeatable-tests) · [Verification status](#verification-status) · [Remaining game checks](#remaining-game-checks)

## Design

On C-455, `[General] SkipIntros=1` skips the startup movie routine. Following the [FusionFix opening page timing](https://github.com/ThirteenAG/WidescreenFixesPack/blob/master/source/SplinterCellConviction.FusionFix/dllmain.cpp), Echelon waits for the first `ResetPressStart` and advances on the next update of that menu manager, after the game registers its input listeners. It cancels the pending action on manual input. The movie files and game executable stay unchanged.

- **Entry point.** The game loads a private 32-bit `systemdetection.dll`. It exports `GetHardwareInstance` at ordinal 1 and `GetScoreInstance` at ordinal 2. Both return null. The module pins itself while hooks are active. The worker and the first export call share one-time initialization outside DllMain.
- **Hooks.** Match the resolved import addresses in the executable so named and ordinal imports both work. The DLL's own calls continue through its own import table. The optional menu hook uses the bundled x86 sources of [MinHook 1.3.4](https://github.com/TsudaKageyu/minhook/tree/v1.3.4). The ZIP includes its license.
- **Saves.** A save contains a 0x228-byte header with a UTF-16 name followed by the game’s payload. Writes go to a temporary file and replace the save on close. See [local saves](guide.md#local-saves) for import behavior and file locations.
- **Platform.** Expand single-core masks for the current process and its threads. Request disabled execution-speed throttling and per-monitor DPI awareness with older Windows fallbacks. The game imports its math functions from `d3dx10_41.dll`. Request reference math at initialization and intercept later attempts to enable CPU optimizations. Wine's [D3DX implementation](https://github.com/wine-mirror/wine/blob/master/dlls/d3dx10_43/d3dx10_43_main.c) can return a stub result.
- **Instances.** After loading Echelon, the game creates the single-count semaphore `sc5_semaphore` and exits if another process holds it. With `MultipleInstances=1`, the CreateSemaphoreA import drops that name, so each copy gets a private semaphore. Each process holds a numbered session mutex. The game sets SO_REUSEADDR on discovery, so copies after the first bind the two game UDP channels to an ephemeral port instead of silently sharing them. Any copy also falls back when the fixed port is in use. The log opens `echelon.log` without write sharing and moves on to `echelon.2.log` and so on while another process holds it, even through a different drive letter. `getsockname` still reports the fixed port, and the bridge delivers to the bound one, so Direct IP and Noray work between copies on one PC. LAN discovery needs the fixed ports and does not.
- **Video.** At startup, update `DefaultVideoOptions` and matching `UserVideoOptions.*` settings in the ProgramData copy of `ConvictionUserPC.ini`. Use the adjacent game template on first run and stage changes in a temporary file before replacement. DXGI supplies dedicated memory for the quality estimate. High requires 1 GiB up to 2.1 megapixels, 2 GiB up to 4 megapixels and 3 GiB above that. Otherwise 512 MiB or more selects Medium, smaller positive values select Low and unknown memory skips quality selection. The optional D3D9 CreateDevice and Reset hooks manage window placement and styles while keeping the game’s chosen render dimensions when automatic resolution is active.
- **Native menu.** Identify the unpacked Flash command handler, string helpers and movie invocation function by unique signatures, using the [FusionFix Flash interface](https://github.com/ThirteenAG/WidescreenFixesPack/blob/master/source/SplinterCellConviction.FusionFix/NativeMenu.ixx) as a reference. On C-455, the three connection arrays are still empty when the stock handler returns. Fill them during the main page’s GetConnectionTypes request and validate each append. If an append fails, clear all three arrays and forward the original request. The seven slots fit Find Game, Invite Friend, Join with Code, Direct Play, Local Play, Status and Disconnect. Direct Play and the optional compact Find Game page use the native submenu rebuild callback. A refresh keeps the visible page’s IDs. Only custom IDs consume the selection event. ID 3 starts the game’s LAN browser. Use the movie’s built-in layout without Uplay or Marketplace and hide and disable the Friends label on recognized main and pause layouts. The worker handles session requests and clipboard operations. The worker never accesses the movie.
- **LAN.** Resolve the legacy GameConnect name locally. Serve its configuration GET on a private loopback TCP listener. Track UDP 46000 for discovery and UDP 9103 for gameplay. Enforce a minimum 256 KiB receive buffer. Normalize the address list in recognized session replies, including receives completed through WSAGetOverlappedResult or a callback. The address field layout is version-specific. A split address list spanning multiple WSABUFs is left unchanged.
- **Direct IP.** Online game sockets use private loopback ports. The game sees its original local address and a virtual peer at 192.0.2.1. Only the two fixed channels use the external socket. Echelon frames carry a version, channel and per-session challenge. Both endpoints must use Echelon.
- **Noray.** Both players register over TCP. The same UDP socket registers the private ID, punches, carries game data and sends keepalives. The joining peer requests relay fallback on timeout. The relay reply specifies a port at the server's IPv4 address. Only the opt-in hosted check contacts the deployed services.

References include the [community LAN fix](https://github.com/Maksidrol/scc-lan-fix), [FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack/tree/master/source/SplinterCellConviction.FusionFix) and [Noray server](https://github.com/foxssake/noray/tree/e5a9ff7b7978e467a8a432f0300ce007602277c1). The package contains no game files or third-party mod binaries.

## Public matchmaking

The worker uses the [nohub 0.16.5 protocol](https://github.com/foxssake/nohub/tree/934c6cd8abef6aa23ae5a6f214f23a3082b3a72b) over TCP. Each session sets its game ID with `session/set-game?`. Use a server that accepts this command and allows the configured ID. The default `echelon-c455-ech1` groups compatible builds.

- The original Find Game entry uses stock connection ID 1 and the normal player checks. On the Echelon main menu, handle the online directory request locally and let the game activate its custom match manager. In the original lobby’s find mode, expose the built-in Public Match button alongside Private Match. Map `FindMatch`, `CreateSession` and `CreatePrivateMatch` to search, publish and private code hosting respectively. LAN and ordinary lobbies retain their own handlers.
- The UI thread tracks the originating manager and projected movie while the find lobby is active or a multiplayer action is selected. After a request, the menu update hook checks for status changes at 150 ms intervals. It validates the movie and checks find mode or the selected row before writing a new message. Leaving the lobby, travelling away or reinitializing the connection clears the reference.
- Public Match registers with Noray and publishes a `noray://` OpenID with `protocol=ech1` and a `settings` field containing numeric mode, map and difficulty IDs. It keeps the directory socket open until a peer completes the handshake. Closing the socket removes the listing. A directory outage after pairing leaves the game connection intact.
- Start Matchmaking filters out hidden, locked, incompatible and mismatched rows, and uses `lobby/join?` to resolve an OpenID. If a lobby has disappeared or locked it tries the next candidate. Up to 16 candidates are considered in a stream of up to 4096 records. Only valid Noray IDs are accepted. The directory cannot specify an arbitrary Direct IP target. The compact menu omits the settings field on publish and requests only the protocol on search.
- Two clients can race for one host. The host accepts one peer. The other client may need to retry. After pairing, the worker shares the connection ID and host or guest role with the menu.
- The menu sends game commands from the originating movie. The host creates the session with the selected settings. The guest clears stale results and searches using the inactive ListGames page. While paired, only discovery packets from the partner reach the game. The guest joins a single result, retries empty searches every six seconds and stops after 18 seconds or if the results are ambiguous.
- The game confirms entry with `InitLobby`. The menu then displays **Online Lobby** and preserves the original localized title for local play. Leaving the page cancels automatic navigation. Selecting **Status** resumes it.

## Build from Linux

Use CMake 3.20 or later, Ninja and i686 MinGW-w64 with C++20 support. The release build uses the vendored MinHook sources and requires no downloads once the toolchain is installed. On Ubuntu 24.04, install the tools and build from the repository root.

```sh
sudo apt install cmake ninja-build g++-mingw-w64-i686
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-i686.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build --target package
python3 tests/package.py build
```

The DLL is `build/systemdetection.dll`. CPack writes `build/Echelon-win32.zip` and its `.sha256` file. The package check uses Python 3.10+ and the MinGW binutils to check the archive, checksum, DLL architecture, exports and dependencies.

## Repeatable tests

Configure the MinGW cross-build above, then enable the Windows test driver. The x86 fixture in `tests/flash.cpp` exposes a simulated command handler and a minimal movie interface to the same DLL used for play. It exercises signature lookup, native calling conventions, deferred stock rows, menu filtering, rollback and command routing. It cannot validate the shipped game’s unpacked code, ActionScript runtime, actual input mapping or rendering. Use Xvfb for every run. The input and invite tests use the clipboard. The save test writes simulated saves and registry entries. The Python runner creates disposable Wine or Proton data for each run and ignores existing prefix paths. Always launch the driver through the runner. The test requires Wine with 32-bit support, Python 3.10+, Xvfb, and a D3D9-capable driver for `--video`.

```sh
cmake -S . -B build -DECHELON_TESTS=ON
cmake --build build
xvfb-run -a python3 tests/integration.py build --video
```

For Noray, install Bun and check out the server revision linked above. Run `bun install --production --frozen-lockfile --ignore-scripts` in the server directory. The driver starts and stops its own local instance using test ports 28890–28892, 28809 and 29000–29009. The fallback test alters the two punch endpoints to an unused loopback port while leaving relay negotiation and forwarding on the real server.

```sh
xvfb-run -a python3 tests/integration.py build --video --keys --noray /path/to/noray
```

To include the Find Game tests, install the pinned nohub revision above, run the same Bun install command inside its `nohub/` subdirectory and append `--nohub /path/to/nohub/nohub` alongside `--noray`. The driver uses TCP 29881 on loopback and disables metrics. It tests empty searches, incompatible and locked listings, hosting, cancellation, joining, cleanup and an unavailable server. Close the game first to free its LAN ports.

For Proton, set `STEAM_COMPAT_CLIENT_INSTALL_PATH` to the Steam installation root. Append `--proton "/path/to/Proton 10.0/proton"` to the test command.

### Hosted service check

Run this separately to exercise the [Netfox hosted instances](https://foxssake.github.io/netfox/latest/hosting/). Two simulated clients use the endpoints in `dist/echelon.ini`. The runner substitutes a random game ID so the temporary listing stays out of regular searches. It waits for discovery and gameplay packets over a direct or relayed connection. This check depends on external services and stays out of CI.

```sh
xvfb-run -a python3 tests/integration.py build --hosted
```

## Verification status

| Check | Result |
| --- | --- |
| Release PE32, exact name and ordinal exports, system-only imports | Passed with MinGW-w64 |
| Mixed named and ordinal imports, retained DLL after FreeLibrary, LAN configuration and packet bounds | Passed on Wine 9 and Proton 10 |
| Affinity mask handling and D3DX import interception | Passed on both runtimes |
| Borderless custom-size CreateDevice and Reset, one virtual display | Passed on both runtimes |
| Launch resolution, quality tiers, first-run defaults, player overrides and simulated reset | Passed on Wine and Proton 10 |
| Startup movies, deferred title advance, repeated title visits and independent opt-outs | Passed on Wine 9 and Proton 10 |
| C-455 main menu under Proton Experimental | The game process that displayed the menu took 7.3 seconds from Echelon initialization, compared with 24.0 seconds with movies and a manual keypress. The full Steam launch command took 33 seconds overall. Verified hands-free startup and navigation into Find Game. |
| Conviction C-455 video menu on Proton Experimental | Verified fullscreen 2560×1440 and High on launch and after Reset to Defaults from pending 800×600 and Medium |
| Conviction C-455 on Proton Experimental, keyboard and mouse | Reproduced Find Match and LAN alone before the fix. Verified Direct IP hosting on UDP 49103, Status, Disconnect, Noray code registration, and Local Play reaching the LAN browser. Confirmed the main and Extras menus hide Friends, Uplay and Marketplace. |
| Find Game on Proton Experimental | Verified the original Find Match screen, empty search, Public Match, live status, automatic host creation, Online Lobby title and separate LAN browser. A test guest received discovery replies from the game. A real guest joining a second PC remains unverified. |
| Simulated save import, listing, read, write, removal and acknowledgements | Passed on Wine 9 and Proton 10 |
| Profile loading on Proton Experimental | Imported two saves and loaded the profile. Checkpoint persistence remains unverified. |
| Hosted Netfox nohub and Noray | Two Wine clients listed and joined a match under an isolated game ID and exchanged synthetic discovery and gameplay packets via relay. |
| Simulated Multiplayer commands, LAN pass-through, rollback and opt-out | Passed on both runtimes |
| Menu-driven Direct IP and Noray punch with hotkeys disabled | Passed on both runtimes |
| F7–F10 shortcuts and host clipboard code | Passed on both runtimes |
| Two processes exchanging discovery, session reply and gameplay datagrams over Direct IP | Passed on both runtimes |
| Local nohub 0.16.5, lobby filtering, lifecycle, two-client exchange and offline errors | Passed on Wine 9 and Proton 10 |
| Local Noray 1.5.5 punch and automatic relay after failed direct path | Passed on both runtimes |

## Remaining game checks

1. Play to a checkpoint and change a setting, then restart and confirm both persist. Repeat on native Windows.
2. On native Windows, repeat the in-game menu checks. Check controller navigation and the pause menu’s Friends removal on Windows and Proton. Verify both players reach Online Lobby directly from Find Game, start a mission together and return to Local Play. Repeat with a private invite.
3. Repeat using Direct IP across separate networks. Verify discovery and reconnect after leaving a mission. Repeat with a private Noray server, both normal and relay-only.
4. Play through a checkpoint on Intel and AMD PCs with matching game builds. Record vendor, runtime, frame rate and any divergence. A D3DX call alone cannot prove lockstep stability.
5. Check display transitions, input alignment, alt-tab and mixed-DPI monitors. Repeat with a compatible FusionFix release configured per the [player guide](guide.md#display-and-performance).
