# Contributing to Echelon

The most useful reports right now are [two-PC playtests](docs/development.md#remaining-game-checks). Start with the same game build and Echelon version at both ends. Back up your saves first.

## Report a problem

Include the game build, Echelon version, Windows or Proton version, other mods, connection method, steps, expected result and what happened. For co-op reports, describe both PCs and the last step each player reached. A short redacted log excerpt is usually enough.

Keep invite codes, addresses, user names, full logs and save files private. Follow [the security policy](SECURITY.md) for sensitive reports.

## Submit a change

1. Create a branch for one change. Explain the behavior you want to improve and any compatibility tradeoffs.
2. Follow the existing C++20 style and keep the 32-bit game ABI intact. If a signature is missing or ambiguous, leave the original game behavior available.
3. Add regression coverage where possible. Use synthetic data. Keep game files, personal configurations and generated binaries out of Git.
4. Follow the [build and test instructions](docs/development.md#build-from-linux). Run the package check and the applicable integration tests. Use local services for protocol changes and failure cases.
5. In your pull request, separate automated results from testing in the game. Mention what remains untested and update the player guide when settings or behavior change.

Contributions must be yours to share under the [MIT license](LICENSE). Keep upstream notices with any third-party code.
