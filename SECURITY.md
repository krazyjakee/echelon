# Security and privacy

## Reporting a vulnerability

Use **Security → Report a vulnerability** on the GitHub repository when available. If private reporting is unavailable, open an issue asking for a private contact and omit technical details until a maintainer replies.

Include the `SCCOnline` version, game build, operating system, runtime, relevant settings, impact, and steps to reproduce. Keep invite codes, IP addresses, account names, full logs, saves, and crash dumps out of public reports.

## Playing online

- Private invites use Noray for registration, connection negotiation, and relay fallback. **Find Game** uses nohub for discovery. Public hosts share their Noray ID and match filters with the directory. The default services run at `foxssake.studio`.
- `SCCOnline` provides no transport encryption or peer identity verification. Direct hosts accept the first peer to complete the handshake. Share invite codes privately and use **Disconnect** to end a session.
- Creating an invite replaces the clipboard; joining reads it. Selecting **Status** can display a code on screen. Redact `[Direct] Address` and `[Noray] JoinCode` before sharing `SCCOnline.ini`.
- Diagnostic logging (`scripts\.log\SCCOnline.log`) is on by default (`[Online] Log=1`).
- To disable hosted services completely, pick the **DIRECT IP ONLY** preset (sets `[Noray] Enabled=0` and `[Nohub] Enabled=0`). To disable the mod completely, untick **ONLINE CO-OP** in SCC Mod Manager (`[Online] Enabled=0`).

## Installing updates

The `.asi` plugin runs native code inside the game process. Install releases through SCC Mod Manager (which verifies the BLAKE3 hash in `mods.json`) or build from reviewed source.
