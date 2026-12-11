# Sponsor heart

`sponsor-heart.svg` is the heart in the Sponsor on GitHub buttons (CC0), the same file as in the other ports. The
launcher compiles it in with the page icons and draws it white, before the button label.

# Header art

`header-art.png` (3840x432, RGBA) is the picture behind the launcher's title, on every page. It is compiled into the
launcher (`src/launcher/header_art.cpp`), scaled to the pixels it is shown at and drawn in strips over the header's
gradient, as in the other ports. It is made from the painting by `tools/make-header-art.ps1` (needs ffmpeg), which crops
a band, pads it on the left and fades it from transparent to opaque; only the PNG ships.

# Page icons

`icons/` holds the sidebar's SVGs, the same files as in the other ports, one per page. They are compiled into the
launcher (`src/launcher/page_icons.cpp`). `icons/SOURCES.md` records where each one came from and its license.
