# SoundFont

The Enhanced music is played by FluidSynth with GeneralUser GS 2.0.3 by S. Christian Collins, pinned to commit
`684543d5e5efaef08d02be50dcda8d552478fa60` (see `manifest.json` for the size and SHA-256).

The SoundFont is not committed. `tools/fetch-soundfont.ps1` downloads that exact file, checks its SHA-256 and `build.ps1` stages it
as `soundfonts/GeneralUser-GS.sf2` next to the game with its licence. The game never downloads anything.

GeneralUser GS License v2.0 (`LICENSE-GeneralUser-GS.txt`) allows its use in software projects and the redistribution of the bank in
a package of one's own. It states that the author cannot guarantee the origin of every sample, though none comes from a
commercially published SoundFont or sample CD; the package notice repeats that.
