# Player guide

## Settings in SCC Mod Manager

Every setting in `SCCOnline.ini` appears automatically in SCC Mod Manager’s settings page for **ONLINE CO-OP**. Settings without **NEXT START** apply live while the game runs via `ConvictionReload`.

### Presets
- **STANDARD** — Invite codes, public matchmaking, and Direct IP with automatic relay fallback.
- **RELAY ONLY** — Skips the 3.5-second UDP hole-punch attempt and connects straight through the Noray relay server. Use this on strict/symmetric NATs.
- **DIRECT IP ONLY** — Disables hosted Noray and nohub servers; keeps Direct IP and local LAN active.

### Key settings
- **`[Online] NativeMenu`** — Adds online co-op entries inside **Coop & Multiplayer**. Turn off to use stock menus with hotkeys or INI auto-connect.
- **`[Online] Hotkeys`** — Enables `F7` (Direct host), `F8` (copy invite code), `F9` (join clipboard code/IP), and `F10` (disconnect) while the game window is focused.
- **`[Online] SyncPort`** — UDP port tunneled for **LIVE SETTINGS & CO-OP SYNC** (`Conviction.Sync`). Leave at `0` (`AUTO`) to read `[Sync] Port` from `Conviction.Sync.ini` (default `9113`).
- **`[Online] ConfigServer`** — Answers `gconnect.ubi.com:3074` locally so the LAN menu opens without Ubisoft servers when **LAN CO-OP** (`ConvictionLAN`) is not installed.
- **`[Online] MultipleInstances`** — Allows launching a second copy of the game on one PC for local testing (off by default).
- **`[Nohub] Game`** — Leave blank to isolate public matchmaking automatically by game build (`scc-online-retail-ech2`, `scc-online-ubi2015-ech2`, `scc-online-steam-ech2`). Set a custom shared ID to form a private community pool.

## Playing co-op

### Invite a friend (Noray NAT traversal + relay)
1. Host selects **Invite Friend** (or presses `F8`). When **Code copied** appears, paste the code into a private message.
2. Guest copies just the code and selects **Join with Code** (or presses `F9`).
3. Both players wait until **Online Lobby** opens automatically. If a direct UDP punch fails after 3.5 seconds, the guest automatically falls back to Noray relay.

### Find a public game (nohub)
1. Open **Find Game** and choose mode, map, and difficulty.
2. Select **Public Match** to host publicly, **Private Match** to generate a private invite code, or **Click here to start matchmaking** to join the first compatible listing.

### Direct IP
1. Host forwards UDP `49103` (or `[Direct] Port`) and selects **Direct Play → Host Game** (or presses `F7`).
2. Guest copies `<host-ip>:49103` and selects **Direct Play → Join Game** (or presses `F9`).

### Coexisting with Split Screen
When **SPLIT SCREEN** (`ConvictionSplitscreen.asi`) is installed, **Split Screen** remains directly accessible on the **Coop & Multiplayer** menu, and **Direct Play** + **Local Play** are grouped under **Local / Direct** so all 7 menu slots fit cleanly.

## Troubleshooting

- **Logs:** Check `src\system\scripts\.log\SCCOnline.log` (or press **COPY LOGS** in SCC Mod Manager).
- For [paired playtests](playtest.md), set the hidden `[Online] Diagnostics=1` in the INI before launch. With logging enabled this adds cumulative tunnel counts once a second. It defaults to off.
- **Invite fails to connect:** Copy a fresh code, confirm both players use the same `[Noray]` server/ports, and switch the guest to the **RELAY ONLY** preset.
- **`Conviction.Sync` reports no sync reply:** Confirm both players run the same version of **ONLINE CO-OP** and leave `[Online] SyncPort=0` (`AUTO`) so it matches `Conviction.Sync.ini`.
- **Missing custom menu items:** Check `SCCOnline.log` for `Native Multiplayer menu hook installed`. If your build uses different menu signatures, use `F7`–`F10` or `[Noray]` / `[Direct]` auto-connect and join through the stock LAN menu after `Peer connected` appears.
