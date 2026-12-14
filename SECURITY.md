# Security and privacy

## Reporting a vulnerability

Use **Security → Report a vulnerability** on the GitHub repository when available. If private reporting is unavailable, open an issue asking for a private contact and omit technical details until a maintainer replies.

Include the Echelon version, game build, operating system, runtime, relevant settings, impact and steps to reproduce in a controlled environment. Use local servers and synthetic saves for testing. Keep invite codes, IP addresses, account names, full logs, saves and crash dumps out of public reports.

## Playing online

- Private invites use Noray for registration, connection negotiation and relay fallback. **Find Game** uses nohub for discovery. Public hosts share their Noray ID and match filters with the directory. The default services run at `foxssake.studio`.
- Echelon provides no transport encryption or identity verification. Direct hosts accept the first peer to complete the handshake. Only share a code with someone you trust. **Disconnect** ends the session.
- Creating an invite replaces the clipboard. Joining reads it. Selecting **Status** can show a code on screen. Review screenshots and redact any `DirectIP` or `JoinCode` entries before sharing configuration.
- Diagnostic logging is on by default. Set `EnableLogging=0` under `[General]` to disable it. Earlier builds logged invite codes and account names. Delete old logs you no longer need.
- To avoid both hosted services, set `Enabled=0` in `[Noray]` and `[Nohub]`. LAN and Direct IP remain available. To turn off all Echelon networking, set `EnableLanFix=0` in `[Network]`.

## Installing updates

The DLL runs inside the game process. Obtain the ZIP from the project’s Releases page or build it from reviewed source. Compare its SHA-256 digest with the release checksum before installing. Back up your DLL, settings and saves before upgrading. See [installation](README.md#installation).
