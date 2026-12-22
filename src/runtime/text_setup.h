// The text a session shows, prepared before the game runs. The files the game reads in place of the installed ones are held
// in memory; nothing on disk changes.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/game_text.h"
#include "dos32.h"

namespace sk {

struct TextSetup {
    std::string edition_language, language;
    const dos32_virtual_files* files = nullptr;  // for dos32_virtual; nullptr when the installed files serve
    std::string composed_book;                   // BOOKINT.ENC composed for another language
    std::string voices_index;                    // the index name of the composed VOICES
    std::vector<BookRecord> menu_labels;         // the language's embedded book, corrected like the game's own
    std::string menu_error;
};

// `chosen` is the Language setting. The files stay held until the next call.
TextSetup SetUpText(const std::string& version_id, const std::string& chosen, const std::filesystem::path& game_dir);

}  // namespace sk
