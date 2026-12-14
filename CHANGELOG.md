# Changelog

All notable changes to this project are documented here.

## [0.2.0] - 2026-12-14

### Changed
- Converted from standalone `systemdetection.dll` replacement to **`SCCOnline.asi`**, an Ultimate ASI Loader plugin following the [`sccmods/scc-hello`](https://github.com/sccmods/scc-hello) ecosystem contract.
- Renamed repository to **`scc-online`** with `SCCOnline.ini` (`;@` schema for SCC Mod Manager), `SCCOnline.lang` (11 translations), `VERSION`, `build.bat`, `tools/manifest.py`, and automatic `mods.json` + BLAKE3 release publishing.
- Removed standalone modules now owned by dedicated `sccmods` mods (`orbit` saves, video defaults/borderless window, CPU affinity/EcoQoS, D3DX ref math, intro skipping).
- Moved transport hooks from exe IAT patching to `ws2_32.dll` MinHook detours so `SCCOnline` sits cleanly below `Conviction.Sync` and `ConvictionLAN` with zero `Conviction.Guard` clashes.
- Bumped framed UDP tunnel protocol to `ECH2` and added a third channel (`'S'`) that automatically tunnels `Conviction.Sync` UDP traffic (auto-reading `[Sync] Port` from `Conviction.Sync.ini`, default `9113`), including pre-bound sockets.
- Added `InitializeASI` and live `ConvictionReload` exports and moved logs to `scripts\.log\SCCOnline.log`.
- Added automatic per-build detection (`retail`, `ubi2015`, `steam`) and build-isolated default `nohub` matchmaking pools (`scc-online-<build>-ech2`).
- Added `ConvictionSplitscreen` menu coexistence (preserves **Split Screen** ID `2` alongside **Find Game**, **Invite Friend**, **Join with Code**, and **Local / Direct**).

## [0.1.0] - 2026-12-14

### Added
- Initial experimental standalone Echelon co-op patch (`systemdetection.dll`) for Steam build `C-455_L-340_S-76`.
