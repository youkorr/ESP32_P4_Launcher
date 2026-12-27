# PortallRetro 1.1.5

Play your own retro games on the board over Wi-Fi. This app is the screen, sound and gamepad; the games run in RetroArch on the **PortallRetro server**, a Docker container for an x86-64 Linux machine (Unraid, Proxmox, Debian, Ubuntu…) of the same local network. The app does nothing without it.

## Install

1. Install this app from the Store, open it and note the **ID** it shows (eight characters).
2. On the server, follow the guide: https://github.com/youkorr/PortallGames/blob/claude/eloquent-wright-8rxrli/console/portallretro/INSTALL.md. One script downloads the emulators, builds the image and tests it.
3. Type the ID into the server's **Screen ID** field (Unraid) or its `.env` file, and start the container.
4. The menu appears. **A** starts the demo, Comète. Copy your own games to `roms/<console>` and press **X**.

**Controls:** Select opens the settings (language, controllers, video profile, sound). L + R, or a tap at the top right, pauses a game. HOME opens the launcher's menu. If the picture is slow, choose the video profile **Smooth**. Sound is off by default.

**Screens:** 1024×600, 800×480, 1280×720 and 480×320. Played on a Waveshare 7B and an M5Stack Tab5; 800×480 and 480×320 were tested on a PC, not yet on the boards. P4 Launcher 0.37 or later.

**New in the server 1.4** (the app stays at 1.1.5): the sound no longer has short holes; the pictures get lighter by themselves when the Wi-Fi is weak or shared with a Bluetooth speaker on the board, so the game stays smooth; more covers are found, for Mega Drive, Mega-CD, NES, PS2 and PS3 among others. To update the server, download its script again and run `preparer`: the guide says how.

**Since the app 1.1.5:** a short loss on the Wi-Fi no longer stops the picture for a second or more (server 1.3 or later), nor ends the game; pictures go straight to the panel on a Tab5 when the launcher allows it. The app still works with an older server, and an older app with the new server.

**Legal:** PortallRetro includes no game, BIOS, firmware, key or game licence. The server only ships emulator cores under their own licences and one original demo. Use only games and BIOS files you obtained legally, for example dumped from your own console and cartridges or discs, or bought DRM-free. Downloading copies from third-party sites is not a legal source, and circumventing copy protection is regulated. Emulators that need encrypted firmware or game licences (PS Vita, Xbox, Xbox 360) are not part of PortallRetro.

Use a trusted network and never forward the ports to the Internet.

Client du serveur Docker PortallRetro. Saisis l’identifiant affiché dans le modèle Unraid. PortallRetro ne fournit aucun jeu, BIOS, clé ni licence : utilise uniquement tes propres fichiers obtenus légalement (copie de tes cartouches ou disques, achats sans DRM). Télécharger des copies sur des sites tiers n’est pas une source légale, et le contournement des protections techniques est réglementé.
