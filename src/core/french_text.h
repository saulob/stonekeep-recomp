// The French release's book text, made readable for the 1.2 executable. Interplay laid the French book fonts out like a French
// keyboard (the slot of q draws a, those of the digits draw accents) and its own program converted the text and its numbers; the
// 1.2 code has no such step, and takes the bytes 80h..87h, é, à and ç among them, for cursor commands.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "core/game_text.h"

namespace sk {

struct FrenchTextResult {
    int records = 0;     // texts that changed
    int characters = 0;  // accented letters given a slot
    int words = 0;       // words of the script itself that were wrong or missing
};

// What is wrong in the release's own wording, on UTF-8 records: the fighting skills that lost two words, and two states in each
// other's place. Returns how many; other text stays as it is.
int CorrectFrenchWords(std::vector<BookRecord>* records);

// BOOKINT.ENC, MENUFONT.MMP and BOOKFONT.MMP of the French text, as the release has them, rewritten for the 1.2 code; other
// files in the map are not touched. All or nothing: on failure (damaged or already converted files) the map stays as it was.
bool CorrectFrenchFiles(std::map<std::string, std::string>* files, FrenchTextResult* result, std::string* error);

// The same three files of an installed French edition, corrected in memory; nothing is written.
bool ReadCorrectedFrenchText(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files,
                             FrenchTextResult* result, std::string* error);

}  // namespace sk
