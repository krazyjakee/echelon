# Paired SCCOnline playtests

## Daily loop

The Linux controller runs two peers per case. Each start transfers the current build, INI, language file and worker over SSH. Game data and Proton prefixes stay on each machine. Run from the project root on a graphical desktop with Python 3.11+ and a [test build](development.md#build-and-test-on-linux-mingw-w64--wine).

```sh
cmake --build build
python3 tools/playtest.py cross reverse                  # quick transport check
python3 tools/playtest.py cross reverse --match          # two real co-op matches
```

| Case | Host | Guest |
| --- | --- | --- |
| `cross` | remote | local |
| `reverse` | local | remote |
| `local` | local | local |
| `remote` | remote | remote |

Start with `cross --match` to play a single pair. In another terminal, run `python3 tools/lab/view.py 1` to see and control the first remote game. Use `2` for the second. Remote slots are numbered in argument order, host first within a case. The viewer uses SSH and a private Unix socket. Closing it leaves the game running. Local games appear in labeled Xephyr windows.

- Without a mode flag, the PE32 fixtures exercise discovery, gameplay and settings channels using synthetic packets and exit. Run separately from the Wine integration suite to avoid port conflicts.
- `--play` launches the games for manual navigation. `--lobby` also navigates to the co-op lobby. `--match` additionally clicks Toggle Status after all peers log an open lobby and Conviction.Sync reports compatible settings. If compatibility remains unconfirmed for 30 seconds in the lobby, the controller stops the run. Leave the windows alone until the clicks finish. The menu sequence assumes the staged English Steam build and 1280×720 displays. If someone gets stuck, inspect both screens and toggle Ready manually.
- Type observations in the controller terminal and press Enter to mark the timeline. Use `quit` to stop all peers. Exiting one game ends the run. Use `--seconds 180` for a bounded test including startup. The default limits are one hour for games and 70 seconds for fixtures.
- Use `--sync-asi /path/to/Conviction.Sync.asi` to deploy one test build on both machines. Set the top-level `sync_asi` in your private JSON to make this the default for game runs. Relative config paths resolve beside the JSON file. Use `--stock-sync` to restore both staged base versions for a comparison. These choices leave the base copies untouched.
- For an A/B test, repeat the same case, mission and actions with `--vanilla`. This sets only DesyncFix's D3DXMath, X87Trig and CrtSse2 to zero on both peers. The next regular run restores the staged settings. Use `local remote --match` as same-machine controls. They use loopback, so they also change network conditions.

## Reading a run

The controller prints a private `build/runs/<UTC timestamp>/` path at launch. Inspect `timeline.log` during play and `summary.json` after exit. Receipt times use the controller's monotonic clock. Original log times use each machine's clock. Each peer directory holds CPU, GPU, driver, launcher, Proton version and file hashes in `metadata.json`, plus mod logs, runtime output and worker errors. Review logs before sharing them.

The lab enables the hidden `[Online] Diagnostics=1` and `Log=1` in each slot. `Tunnel totals` counts successful UDP sends to the peer (tx) and forwards to the local application (rx) for discovery (D), gameplay (G) and Conviction.Sync (S). `failed` counts send errors. `game_idle_ms` measures time since the last inbound gameplay forward, or -1 before the first. Samples arrive about once per second, so endpoints can differ at shutdown. Zero send errors does not guarantee delivery.

For `--match`, check each peer's `sync.jsonl`. The controller records changes from Sync's status file and looks for `CompatReady=1`, `Locked=1` and `Match=1` together. A lobby confirmation alone is insufficient. In St. Petersburg the first match lock can take two minutes from launch, even though gameplay packets start during the intro. A compatibility loss during play fails the report. The worker clears the test slot's previous Sync status and saved host settings before launch so a previous guest's restart overrides cannot affect a new run.

After a confirmed match, a return to `Match=0` sets `match_ended` and fails the `--match` run even if settings remain compatible or players rejoin. Record any on-screen error before dismissing it. A normal exit to the menu can produce the same transition. Stop the controller while still playing if you want to end a timed comparison early.

The report also looks for at least ten new gameplay packets each way in three consecutive sampling intervals. This helps flag a missed Ready click. A short run can end before that threshold. Neither traffic nor DesyncFix's startup MathHash measures live simulation state. Compare the same events on both screens, especially around the first visible disagreement. Mark the event and look for idle periods, timeouts, mismatched builds or skipped patches around it.

Exit status 1 means the report flagged a problem or a worker failed. On Proton Experimental 11.0-20261209, the stock Conviction.Sync 3 from the December 10 mod bundle logged that it could not patch GetPrivateProfileStringA and disabled settings sync. This happened even when the lobby opened and gameplay continued. To reproduce that baseline with trusted peers in the isolated lab, use `cross --match --stock-sync --allow-unsynced`. This permits the Ready click without waiting for confirmation. It does not bypass the plugin’s own checks. Expect a failed report and S=0/0 with that stock build. A passing fixture verifies the tunnel only.

## Configuring another lab

Keep the private configuration in `build/lab.json` (mode 0600), or pass `--config` to both commands. Start from [example.json](../tools/lab/example.json). Replace the documentation addresses with reachable IPv4 addresses, choose a trusted key-based SSH destination and set the private lab root on each machine. The optional `exec` array prefixes the remote command with a launcher of your choice. Store host-specific settings only in the private config.

For remote play, provision one dedicated X display per game, set `displays` to the corresponding display names and install xdotool and x11vnc. Check that graphics acceleration works on each display. The menu automation requires 1280×720 and sends input to the selected display. Never point it at a personal desktop.

The first pair uses UDP 49103 and each additional pair increments it. `--port` changes the starting port. Allow these ports only between test machines. The controller disables Noray and nohub, uses Direct IP, enables multiple instances and assigns real games a Sync port starting at 9113 per machine. You can run as many remote slots as you have dedicated displays.

**Keep the lab outside disposable build trees or back it up before cleaning.** A full clean of `build/` also removes any lab, private config and runs stored there.

1. Install Xephyr, xdotool and TigerVNC Viewer locally. Both machines need Python, a working graphics stack and Wine or the same Proton distribution. The example uses Wine. For Proton, set each node’s `launcher` to `["/path/to/proton", "run"]` and set `STEAM_COMPAT_CLIENT_INSTALL_PATH` in its `env` object. Use absolute paths in `env`. A local-only fixture run works without a config using Wine and a display.
2. On each machine create a private lab root (0700). Copy only the clean game `data/`, `src/` and `gameinfo.ini` into `base/` there. Leave personal saves, accounts, Steam profiles and existing mods out. Use a licensed installation. The tested copy uses the [Win32 Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) as `base/src/system/dinput8.dll` and [SCC mods 2026.12.10.4](https://github.com/sccmods/modmanager/releases/tag/mods-2026.12.10.4) in `base/src/system/scripts/`. Include the ASI, INI and language files for ConvictionDesyncFix, Conviction.Sync, ConvictionSystem, ConvictionWindowed and ConvictionNoSteam. The latter provides local test profiles for direct launches. Set Windowed StartMode=2, Width=960, Height=540, FPSLimit=30 and PauseOnFocusLoss=0. Automation overrides StartMode to 1.
3. For Proton, initialize each `play1/compat` and `play2/compat` as a separate compatibility directory. Set the launcher's environment from the config, DISPLAY to that slot's screen and STEAM_COMPAT_DATA_PATH to the absolute compatibility path. Run `proton run /absolute/path/to/UbisoftGameLauncherInstaller.exe /S` from the game's redistributables for each. Check for `pfx/drive_c/Program Files (x86)/Ubisoft/Ubisoft Game Launcher/ubiorbitapi_r2.dll`. For Wine, install the same prerequisite using the corresponding `playN/prefix` as `WINEPREFIX`. Use a manual first launch to initialize video settings if needed.
4. The worker creates per-slot game trees on first use and links shared data and UMDS bundles. It refreshes the staged scripts and this project's build each launch. After changing core game files or removing a mod, move old slot `src/` trees aside while the games are stopped. Smoke tests use separate `probeN/` directories.
