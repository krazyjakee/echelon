# Preparing a release

1. Review [remaining playtests](development.md#remaining-game-checks). While the two-PC mission and checkpoint checks are open, mark the release as a pre-release and list those gaps prominently.
2. Match the version in `CMakeLists.txt` to the changelog. Date the entry and use the corresponding `vX.Y.Z` tag for the reviewed commit.
3. Follow the [build and test instructions](development.md#build-from-linux) from a clean checkout. Run local networking tests and the separate [hosted check](development.md#hosted-service-check). Record the runtimes and whether the hosted connection used a relay.
4. Check the tag’s **Build and test** workflow. Download its artifact and unpack the outer Actions archive. From the folder containing the two files, run `sha256sum -c Echelon-win32.zip.sha256`. Inspect the inner ZIP for the DLL, settings, documentation and license notices.
5. Draft a GitHub release for that tag. Attach **Echelon-win32.zip** and **Echelon-win32.zip.sha256** together. Include the target game build, backup instructions, local save behavior and known limitations. Review the release and enable private vulnerability reporting in repository settings before inviting reports.
6. After publication, verify both downloads and their checksum. For Steam, adapt the [Community Guide draft](steam-guide.md) with a link to the published release.
