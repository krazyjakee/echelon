# Echelon

An unofficial co-op patch for **Tom Clancy’s Splinter Cell Conviction** on PC. Invite a friend with a code, find a public match, or connect over LAN or Direct IP from the game’s **Coop & Multiplayer** menu.

**Experimental · Steam build `C-455_L-340_S-76`**

The menus have been tested in-game on Proton. Two test clients have exchanged packets through the hosted services. A full co-op mission on two PCs, native Windows, checkpoint persistence in-game, mixed Intel/AMD play and FusionFix compatibility still need [playtesting](docs/development.md#remaining-game-checks).

[Installation](#installation) · [Play with a friend](#play-with-a-friend) · [Player guide](docs/guide.md) · [Build from source](docs/development.md#build-from-linux) · [Contribute](CONTRIBUTING.md)

## Installation

You need your own [Steam copy of Conviction](https://store.steampowered.com/app/33220/) on each PC. Both players should install the same version of Echelon.

> **Back up your saves first.** Echelon copies saves from the account with the most recent Conviction save into `%APPDATA%\Echelon\savegames\2`. New progress stays local and does not sync to the cloud. [Save locations and backups](docs/guide.md#local-saves)

1. Download **`Echelon-win32.zip`** from the repository’s **Releases** page, or [build the ZIP](docs/development.md#build-from-linux). The source archives omit the DLL.
2. Close the game. In Steam, select **Manage → Browse local files** and open `src/system`. Find `conviction_game.exe` there.
3. Back up the original `systemdetection.dll` and any existing `echelon.ini` or `dxvk.conf` outside the game folder. For a complete rollback, also back up [your video settings](#removal).
4. Copy **`systemdetection.dll`** and **`echelon.ini`** from the ZIP’s `src/system` into the same folder as the executable. Use only one replacement for this DLL. The optional `dxvk.conf` sets a one-frame latency limit. Merge it with any existing DXVK settings.
5. Launch through Steam and look for **Invite Friend** under **Coop & Multiplayer**. Proton needs no DLL override. Restart the game after changing the INI.

## Play with a friend

1. The host selects **Invite Friend**. When **Code copied** appears, send the clipboard contents privately.
2. The other player copies just the code and selects **Join with Code**.
3. Both players stay in the menu until **Online Lobby** opens. Select **Status** to resume after leaving the menu or **Disconnect** to end the session.

| To play | Choose |
| --- | --- |
| On the same network | **Local Play** → **Create** on the host, **Refresh** on the other PC |
| With a public partner | **Find Game** → choose matching mode, map and difficulty → **Public Match** to host or **Click here to start matchmaking** to join |
| By IPv4 address | **Direct Play** → **Host Game** or **Join Game**. See [Direct IP setup](docs/guide.md#direct-ip) |

Invites and matchmaking use [Netfox’s hosted services](https://foxssake.github.io/netfox/latest/hosting/) at `foxssake.studio`. Noray connects peers and can relay traffic. nohub lists public games. Both are shared test services. LAN and Direct IP work independently.

**Privacy** — connections are unencrypted and peers can see your IP address. Echelon cannot verify who joins. Share codes privately and use **Public Match** only if you want strangers to join. See [network settings](docs/guide.md#advanced-settings) and [reporting concerns](SECURITY.md).

## Configuration and troubleshooting

Edit `src/system/echelon.ini` with the game closed. Common changes include [restoring startup movies](docs/guide.md#fast-startup), [setting a borderless window](docs/guide.md#display-and-performance) and [using keyboard shortcuts](docs/guide.md#connection-help).

- **Missing menu entries** — confirm the DLL sits beside the game executable and both `EnableLanFix` and `NativeMenu` are enabled. Check the [compatibility notes](docs/guide.md#optional-hotkeys-and-compatibility).
- **An invite fails** — copy a fresh code, confirm both players use the same server settings and try `RelayOnly=1` under `[Noray]` on the joining PC.
- **No public games** — each search runs once. Try different filters, search again or host a game.

## Removal

Close the game, remove Echelon’s DLL and INI, then restore the files you backed up. Revert DXVK changes if applicable. Steam’s file verification can restore the original DLL. Keep a copy of your Echelon saves. Your original saves won’t include progress made in Echelon.

Echelon also updates video defaults in `%ProgramData%\Ubisoft\Conviction\ConvictionUserPC.ini`. Restore your backup to undo those changes. On Proton, look under `steamapps/compatdata/33220/pfx/drive_c/ProgramData`.

## Development and credits

See the [build and test instructions](docs/development.md#build-from-linux), [changelog](CHANGELOG.md) and [contributing guide](CONTRIBUTING.md). The build targets 32-bit Windows using MinGW-w64 on Linux.

Echelon’s original code uses the [MIT license](LICENSE). The bundled [MinHook 1.3.4](https://github.com/TsudaKageyu/minhook/tree/v1.3.4) and its disassembler retain their notices in `third_party/minhook/LICENSE.txt` in the source and `licenses/MinHook.txt` in the ZIP. Thanks to [FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack), the [community LAN fix](https://github.com/Maksidrol/scc-lan-fix), [Noray](https://github.com/foxssake/noray) and [nohub](https://github.com/foxssake/nohub).

Echelon is an independent community project. Ubisoft has no affiliation with it. The release contains no game files.
