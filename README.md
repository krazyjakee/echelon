# scc-online (ONLINE CO-OP)

Internet co-op mod for **Tom Clancy’s Splinter Cell: Conviction** on PC, built for **[SCC Mod Manager](https://github.com/sccmods/modmanager)** (`sccmods`).

Invite a friend with a code (automatic UDP hole-punching + relay fallback—no VPN or admin install required), find a public match, or connect by Direct IP directly from the game’s **Coop & Multiplayer** menu.

**Experimental · Works alongside `sccmods` (`Conviction.Sync`, `ConvictionDesyncFix`, `ConvictionSplitscreen`, `ConvictionSystem`, `ConvictionLAN`)**

[Install with SCC Mod Manager](#install-with-scc-mod-manager) · [Play with a friend](#play-with-a-friend) · [Player guide](docs/guide.md) · [Build and test](docs/development.md)

## Features

- **Invite Codes with NAT Traversal & Relay Fallback** — **Invite Friend** / **Join with Code** powered by [Noray](https://github.com/foxssake/noray). Tries direct UDP hole-punching for 3.5 seconds and falls back to relay automatically.
- **Public Matchmaking** — **Find Game** powered by [nohub](https://github.com/foxssake/nohub), using the game’s native **Find Match** screen (mode, map, difficulty) and automatic per-build pools (`retail`, `ubi2015`, `steam`).
- **Direct IP** — **Direct Play** hosts or joins by IPv4 address on UDP `49103` (configurable).
- **Ecosystem Coexistence** —
  - Tunnels **`Conviction.Sync`** (default UDP `9113`, auto-read from `Conviction.Sync.ini`) over the same connection so co-op mod/settings verification completes cleanly online.
  - Hooks `ws2_32.dll` directly so it sits below `Conviction.Sync` and `ConvictionLAN`’s exe IAT hooks with zero `Conviction.Guard` clashes.
  - Preserves **Split Screen** when `ConvictionSplitscreen.asi` is installed.
  - Supports live settings reload via `ConvictionReload` and logs to `scripts\.log\SCCOnline.log`.

## Install with SCC Mod Manager

1. Open **[SCC Mod Manager](https://github.com/sccmods/modmanager)** (1.1 or newer).
2. Copy `https://github.com/krazyjakee/scc-online` (or `krazyjakee`), then select **+ → SOURCES → PASTE SOURCE**.
3. Install **ONLINE CO-OP** (`SCCOnline`) from **+** (alongside **ASI LOADER**, **CO-OP DESYNC FIX**, and **LIVE SETTINGS & CO-OP SYNC**).
4. Start the game and open **Coop & Multiplayer**.

### Manual install (without the manager)

Download **`SCCOnline.zip`** from the repository’s **Releases** page and extract `SCCOnline.asi`, `SCCOnline.ini`, and `SCCOnline.lang` into `<game>\src\system\scripts\` (requires [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)).

## Play with a friend

1. The host chooses **Invite Friend**. When **Code copied** appears, send the clipboard text privately.
2. The guest copies just the code and chooses **Join with Code**.
3. Both players stay on the menu until **Online Lobby** opens automatically. Select **Status** to resume or re-copy the code, or **Disconnect** to end the session.

| To play | Choose |
| --- | --- |
| With a friend (no port forwarding) | **Invite Friend** on host → **Join with Code** on guest |
| With a public partner | **Find Game** → pick mode, map, difficulty → **Public Match** or **Click here to start matchmaking** |
| By IPv4 address | **Direct Play** (or **Local / Direct** when Split Screen is installed) → **Host Game** / **Join Game** |
| On the same LAN / ZeroTier | **Local Play** → **Create** / **Refresh** |

> **Hotkeys** (optional, toggleable live in SCC Mod Manager): `F7` hosts Direct IP, `F8` copies a new invite code, `F9` joins using a copied code or IP, and `F10` disconnects.

Invites and public matchmaking default to [Netfox’s hosted services](https://foxssake.github.io/netfox/latest/hosting/) at `foxssake.studio` (shared test instances). You can point `[Noray]` and `[Nohub]` at your own self-hosted servers in SCC Mod Manager or `SCCOnline.ini`.

**Privacy** — tunnel traffic is unencrypted and peers can see your IP address. Share private invite codes only with people you trust and use **Public Match** only when you want strangers to join. See [SECURITY.md](SECURITY.md).

## Compatibility notes

- **Co-op Desync Fix & Live Settings Sync:** Strongly recommended on both PCs for mixed Intel/AMD or Windows/Proton sessions. `SCCOnline` automatically tunnels `Conviction.Sync`’s UDP port (`[Online] SyncPort=0` reads `Conviction.Sync.ini`).
- **LAN CO-OP (`ConvictionLAN`):** Optional. `SCCOnline` provides its own offline `gconnect.ubi.com` config server when `ConvictionLAN` is absent and coexists cleanly if `ConvictionLAN` is installed.
- **Game builds:** Transport hooks work across Retail 1.04, Ubisoft Connect 2015, and Steam builds, with automatic per-build public matchmaking pools. If a build’s native Flash menu signatures are unavailable, the stock menu is retained and hotkeys (`F7`–`F10`) / INI auto-connect remain available.

## License and credits

Original code is [MIT licensed](LICENSE). Bundles [MinHook 1.3.4](https://github.com/TsudaKageyu/minhook/tree/v1.3.4) (`third_party/minhook/LICENSE.txt`). Built following the [sccmods/scc-hello](https://github.com/sccmods/scc-hello) template. Thanks to [sccmods](https://github.com/sccmods), [FusionFix](https://github.com/ThirteenAG/WidescreenFixesPack), [Noray](https://github.com/foxssake/noray), and [nohub](https://github.com/foxssake/nohub).

Not affiliated with or endorsed by Ubisoft.
