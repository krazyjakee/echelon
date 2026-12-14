# Contributing to scc-online

Start with the same game build and `SCCOnline` version at both ends. Back up your saves first (SCC Mod Manager backs them up automatically).

## Report a problem

Include the game build, `SCCOnline` version, Windows or Proton version, other installed mods, connection method, steps, expected result, and what happened. Attach a redacted excerpt of `scripts\.log\SCCOnline.log` (or **COPY LOGS** from SCC Mod Manager).

Keep invite codes, IP addresses, user names, full logs, and save files private. Follow [SECURITY.md](SECURITY.md) for sensitive reports.

## Submit a change

1. Create a branch for one change. Explain the behavior you want to improve and any compatibility tradeoffs with other `sccmods` plugins.
2. Keep the C++20 code compatible with both **MSVC x86 (`build.bat`)** and **MinGW-w64 x86 (`CMakeLists.txt`)**, with system-only DLL imports.
3. Preserve SCC Mod Manager’s `;@` INI schema in `SCCOnline.ini` and translations in `SCCOnline.lang`.
4. Run the package check (`tests/package.py`) and integration tests (`tests/integration.py` / `tests/run.bat`).
5. Separate automated test results from in-game playtesting in your PR and update [docs/guide.md](docs/guide.md) when settings change.

Contributions must be yours to share under the [MIT license](LICENSE). Keep upstream notices with any third-party code.
