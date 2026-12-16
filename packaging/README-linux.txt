Stonekeep Recompiled @VERSION@ for Linux x86_64 (experimental)
==============================================================

A native recompilation of Stonekeep (Interplay, 1995). The game is not included: you need your own legally obtained
copy: GOG.com English, French, German or Brazilian Portuguese (installed, or its offline installer), the 1995
retail CD-ROM (installed, or just the CD as an ISO or BIN/CUE image or a copy of its files) or the unofficial
Russian compilation (its ISO). Folders, ISO, BIN/CUE and ZIP files are read directly; Interplay's patch 1.2 is not needed.
The program itself contains code translated from the original executable, that executable's code and initial data, and
the game's text and fonts for the four text languages. They remain the property of their owner.
No Wine, Proton, DOSBox or emulator is used.

1. Make the AppImage executable (chmod +x, or Properties > Permissions) and start it.
2. On the Play page, choose a game file or the folder of your Stonekeep installation or CD (or a folder that holds it). The installation
   is copied into game/prepared beside the AppImage; the original is never changed.
3. Press Play.

Your saves and settings are kept in user/, logs and crash reports in logs/, beside the AppImage. When that folder
cannot be written to, they go to $XDG_DATA_HOME/stonekeep-recompiled (usually ~/.local/share/stonekeep-recompiled).
STONEKEEP_PORTABLE_DIR chooses another folder.

The launcher offers newer releases when it finds one (About > Updates checks on request) and replaces this AppImage
only when you ask. Your game/, user/ and logs/ are not touched. Updating needs curl and an AppImage in a writable folder
of your own.

Requirements: glibc 2.31 or newer (Ubuntu 20.04 and later), a Vulkan driver, X11 or Wayland.
Steam Deck: add the AppImage to Steam as a non-Steam game. In Gaming Mode the launcher uses its own folder picker;
View + Menu together open the in-game settings menu (F10). STONEKEEP_FILE_CHOOSER=builtin or native chooses the picker.
When FUSE is not available the AppImage extracts itself to a temporary folder and runs from there;
APPIMAGE_EXTRACT_AND_RUN=1 forces that. It is a native Linux program: Wine and Proton are not needed.
Logs and crash reports (stonekeep_NNN.crash.txt) are in logs/. Linux and the Steam Deck are experimental and
have not yet been run on Steam Deck hardware.

Licences of the included components are in usr/share/licenses/StonekeepRecompiled inside the AppImage
(--appimage-extract unpacks it).
