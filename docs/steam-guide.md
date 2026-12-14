# Playing Conviction co-op with Echelon

Echelon is an experimental community patch for the Steam PC build `C-455_L-340_S-76`. It adds invites, public matchmaking and Direct IP to the game’s multiplayer menu. In-game menus have been tested under Proton. A complete mission on two PCs still needs verification.

## Before you start

Both players need a copy of Conviction and the same version of Echelon. Back up your saves. The patch copies saves from the account with the most recent Conviction save into a separate local folder at `%APPDATA%\Echelon\savegames\2`. New progress does not sync to the cloud.

## Install

1. Open the Echelon project’s GitHub Releases page and download **Echelon-win32.zip**.
2. Close the game. In your Steam library, right-click Conviction and select **Manage → Browse local files**.
3. Open **src → system**. Back up **systemdetection.dll** and any existing **echelon.ini** outside the game folder.
4. Copy **systemdetection.dll** and **echelon.ini** from the ZIP’s **src → system** folder next to **conviction_game.exe**.
5. Launch through Steam and open **Coop & Multiplayer**.

## Invite a friend

The host selects **Invite Friend** and sends the copied code in a private message. The other player copies the code and selects **Join with Code**. Stay in the menu until **Online Lobby** opens. Select **Status** to resume or **Disconnect** to end the session.

Invites use Netfox’s hosted Noray service. Public matchmaking also uses nohub. Connections are unencrypted and peers may see each other’s IP addresses. Keep your code private, including in screenshots.

If both players are on the same home network, choose **Local Play**. The host selects **Create** and the other player selects **Refresh**.

## Uninstall

Close the game and restore the files you backed up. Steam’s file verification can restore the original DLL. Keep your local saves and see the included README for video settings and backup locations.
