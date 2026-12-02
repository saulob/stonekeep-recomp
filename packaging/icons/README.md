# Application icon

`app-icon.svg` is the source of truth: the gamepad of the family's application icon (SVG Repo, "Ecommerce Duotone Filled
Icons", svgrepo.com/svg/425126, CC0), the same file as Catherine Full Body's, with its two fills set to the launcher
accent `#ED8C33` and action edge `#9E541A` (`src/launcher/main.cpp`); the shape is unchanged. No game asset is used.
`app-icon-<size>.png` and `app-icon.ico` (16 to 256 pixels, 32-bit with alpha) are renderings of it, compiled into both
executables as their first icon (`src/stonekeep.rc`): Explorer, the taskbar and the launcher and game windows show it.

```powershell
py -3 tools\make-app-icon.py           # renders with rsvg-convert (MSYS2 mingw-w64-clang-x86_64-librsvg)
py -3 tools\make-app-icon.py --check   # verifies the committed ICO and PNGs and their colours
```
