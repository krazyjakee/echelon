# Player guide

[Installation and removal](../README.md#installation) · [Play co-op](#play-co-op) · [Display settings](#display-and-performance) · [Advanced settings](#advanced-settings)

## Fast startup

Echelon skips the startup movies and advances the first **Press Any Key** screen automatically. To restore both, set `SkipIntros=0` under `[General]` in `src/system/echelon.ini` and restart. The setting works independently of the multiplayer menu. It leaves story movies alone. If you use FusionFix, enable startup skipping in only one mod.

## Local saves

On first use, Echelon copies existing Conviction saves if its local save folder is empty. If several accounts have saves, it chooses the account with the newest file. The originals stay in place. New progress stays local and does not sync to the cloud or back to the original folder.

| Platform | Echelon save folder |
| --- | --- |
| Windows | `%APPDATA%\Echelon\savegames\2` |
| Proton | `steamapps/compatdata/33220/pfx/drive_c/users/steamuser/AppData/Roaming/Echelon/savegames/2` |

Close the game before copying this folder. Keep a backup outside the game folder and Proton prefix, especially before switching versions or removing the patch.

## Play co-op

Install the same version of Echelon on both PCs. Open **Coop & Multiplayer**.

### Play with a friend

1. One player chooses **Invite Friend**. When **Code copied** appears, paste the code into a private message and send it to your friend.
2. Your friend copies just the code, then chooses **Join with Code**. There’s no need to type or paste anything in the game.
3. Stay on this screen. The **Online Lobby** opens automatically when you connect. Choose your settings and get ready to play.

If you’re both on the same home network, choose **Local Play** to open the **LAN** screen. One player selects **Create**. The other selects **Refresh** and joins the game.

### Find a public game

Choose **Find Game**, then pick a game mode, map and difficulty on the **Find Match** screen.

- **Join a game** by choosing **Click here to start matchmaking**. Each search runs once. If nothing matches, try different settings or search again.
- **Host a game** by choosing **Public Match**. Anyone searching with the same settings can join. **Private Match** works like **Invite Friend** and keeps your game out of public searches.

Stay on **Find Match** while you connect. Echelon opens the **Online Lobby** and joins you to your partner automatically. The host can still change the settings before you start.

If you see **Quick Match** and **Host Public** instead, use those to join or host without choosing search settings.

### Connection help

- **Status** shows your progress. While waiting for a friend, select it to copy your invite code again. If you left the menu while connecting, select **Status** to resume.
- **Back** stops the lobby from opening automatically and keeps your connection open. To stop hosting or switch games, leave the lobby and choose **Disconnect**.
- **Direct Play** lets you play using an IP address. The host chooses **Host Game** and shares their address. The other player copies it and chooses **Join Game**. If you need help setting this up, see [advanced settings](#advanced-settings).
- **Keyboard shortcuts** work while the game is in focus. F7 hosts a direct game, F8 copies a new invite, F9 joins with a copied code or address, and F10 disconnects. After using a shortcut to host or join, select **Status** to open the lobby when you connect.

Only share private codes with people you trust. Creating an invite replaces what you last copied. Selecting **Status** can display your code on screen. Hide it before sharing screenshots. Other players may see your IP address, and Echelon can’t verify who joins.

### Test on one PC

Back up your saves before testing. Both copies share your saves, so avoid saving from two sessions at once. Echelon lets you run a second copy of the game. Steam starts only one, so launch the second copy outside Steam. On Linux, run this from the game's `src/system` folder, adjusting the paths to your Steam library:

```sh
STEAM_COMPAT_DATA_PATH=~/.steam/steam/steamapps/compatdata/33220 \
STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.steam/steam SteamAppId=33220 \
~/.steam/steam/steamapps/common/"Proton - Experimental"/proton run "$PWD/conviction_game.exe"
```

In the first copy choose **Direct Play → Host Game**. Copy `127.0.0.1`, then choose **Direct Play → Join Game** in the second copy. **Local Play** can't connect two copies on the same PC. The second copy writes `echelon.2.log`. Set `MultipleInstances=0` under `[General]` to allow only one copy.

## Display and performance

Echelon updates Conviction’s own **Video Settings → Reset to Defaults** values at launch. Under `[Video]`, both options default to enabled.

- `AutoResolution=1` uses a valid launch argument such as `-resolution=2560x1440`, then the `[Window]` width and height, then the selected display's current resolution. With no display selected, the primary monitor supplies the startup default.
- `AutoQuality=1` picks Low, Medium or High using the adapter’s reported dedicated memory and launch resolution. This is an estimate. If memory is unavailable, Echelon leaves quality alone.

Apply a different resolution or quality in the game to keep that choice across launches. Echelon compares each profile with the previous defaults separately for fullscreen size, windowed size and graphics quality. Values equal to the old defaults follow the new defaults, even if selected manually. Reset to Defaults resumes automatic selection. Set either option to `0` to stop updating those values. Disabling the feature leaves the last saved settings in place.

- Leave `Borderless=0`, `Width=0` and `Height=0` to keep the game's display mode. Set `Borderless=1` for a monitor-sized window. A different render aspect ratio can stretch the image.
- With borderless off, setting both dimensions creates a centered framed window clamped to the work area. `Monitor=0` places the window on its nearest display. Positive numbers follow Windows monitor enumeration starting at 1. With auto resolution off, window overrides force the requested back buffer size.
- Optional [FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack/releases/tag/scc) provides game-specific ultrawide HUD and FOV corrections. In releases with the legacy INI, set `[LAN] FixLAN=0`, `[GENERAL] ForceCPUAffinityToAllCores=0` and `SkipSystemDetection=0`. Set `[DISPLAY] WindowedMode=0` if Echelon controls the window. Use only one window manager. Avoid builds with unconditional LAN replacement for online play. FusionFix has its own loader requirements.
- Keep `ForceD3DXRefMath=1` on both PCs. The actual math implementation depends on the runtime. `FixCpuAffinity` intercepts single-core pinning and `DisableEcoQoS` requests full-speed scheduling where supported. No frame-rate gain or desync fix has been measured in-game.

## Advanced settings

The [Steam store](https://store.steampowered.com/app/33220/) lists the original online services as discontinued. Echelon uses the game’s built-in discovery in the background for online play.

Set `OriginalUI=0` in `[Nohub]` to use the compact **Quick Match** and **Host Public** submenu. It also serves as a fallback if the menu update hook is unavailable. Quick Match ignores settings and can join either kind of public listing. Compact hosts have no settings tag, so use Quick Match to find them.

The default directory is the [Netfox hosted nohub service](https://foxssake.github.io/netfox/latest/hosting/) at `foxssake.studio:12980`. For a self-hosted [nohub](https://github.com/foxssake/nohub) instance, set `Host` and the TCP `Port` (normally 9980) under `[Nohub]`. Both players need the same directory, `Game` ID and Noray server. Use a different game ID for a separate community. Anyone who knows the ID can use the same filter.

Set `Enabled=0` under `[Nohub]` to remove Find Game. Turning off Noray disables both code and public play. Direct IP and ordinary LAN work independently of the directory.

### Optional hotkeys and compatibility

Under `[Network]`, set `Hotkeys=0` for menu-only controls or `NativeMenu=0` to keep only the original game menus. Both default to enabled. If the menu is missing, check `echelon.log` for `Native Multiplayer menu hook installed` and `Echelon Multiplayer menu populated`. A build with unsupported menu functions keeps the original menu. Use the INI or the [keyboard shortcuts](#connection-help) with the game focused.

After starting a connection with a shortcut or the INI, select **Status** in **Coop & Multiplayer** to open the lobby automatically when connected. If menu updates are unavailable, follow the instructions under **Status**. With the patch menu disabled, wait for `Peer connected` in the log, then use the original LAN screen to create or join.

### Direct IP

The host forwards **UDP 49103** to the host PC for internet play and allows that port through the firewall. The other player copies the host's reachable IPv4 address, such as `203.0.113.10:49103`, then selects **Direct Play → Join Game** or presses F9. The example uses a documentation address. Use Invite Friend when the host cannot accept inbound connections.

To start automatically, set `Host=1` under `[Network]` on the host and set `DirectIP` to the host's address on the joining machine. Set `DirectPort` on both PCs if you change the port. A port in `DirectIP` overrides the joining PC's default.

### Private games

Share the join code privately. The joining PC tries a direct UDP path for 3.5 seconds and requests a relay if the handshake fails. Set `RelayOnly=1` on the joining PC to skip the direct attempt. For automatic connections use `AutoHost=1` on one PC and `JoinCode` on the other under `[Noray]`. The host gets a fresh code on each registration. Leave other auto-start fields empty or off. Startup priority is DirectIP, Direct host, JoinCode, then AutoHost.

The default [Netfox hosted Noray service](https://foxssake.github.io/netfox/latest/hosting/) uses `foxssake.studio` on TCP 8890 and UDP 8809. Both hosted services are shared test instances. Availability can vary. Echelon contacts them when an online action is requested. For regular use, run [Noray](https://github.com/foxssake/noray) and set both clients to the same host, TCP control port (8890) and UDP registrar port (8809). The server also needs its configured UDP relay range reachable. `Enabled=0` under `[Noray]` disables code-based play. `EnableLanFix=0` disables all Echelon networking.

Direct hosting accepts the first peer to complete the handshake. Transport is unencrypted and does not verify identity. Hosting with a code replaces clipboard text. Joining through the menu or F9 reads it. Keep your code and any INI containing it private.
