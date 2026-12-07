// The game's CONFIG file: the Options menu's Music, Sound FX and Mouse Sensitivity, which SK.EXE reads at start and
// never writes. Only those three keys are touched, every other line stays as the release shipped it.
#pragma once

#include <filesystem>
#include <string>

namespace sk {

struct GameOptions {
    int music = -1; // 0..9, -1 leaves the key alone
    int sfx = -1;
    int mouse = -1;
};

// `text` with the given keys set (added when missing); line endings and every other line kept.
std::string RewriteConfig(const std::string& text, const GameOptions& options);

// Writes CONFIG in `game_dir`, which must be an existing folder, through a temporary file renamed over it. A game
// folder without a CONFIG is left alone. Returns false and fills `error` when nothing was written.
bool UpdateGameConfig(const std::filesystem::path& game_dir, const GameOptions& options, std::string* error);

// The same for the player's own CONFIG, kept outside the game folder (user\config\<edition>\CONFIG): `config` is
// written, starting from itself when it exists and from `seed` (the release's CONFIG in the game folder) when it does not.
// The game reads `config` once it exists and `seed` until then (save_vfs.h).
bool UpdateGameConfigFile(const std::filesystem::path& config, const std::filesystem::path& seed, const GameOptions& options,
                          std::string* error);

} // namespace sk
