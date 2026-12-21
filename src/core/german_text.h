// The German release's book text, made readable for the 1.2 executable. Interplay laid the German book fonts out like a German
// keyboard (the slot of y draws z, punctuation slots draw umlauts) and converted the text as its own 1.1 program read it; the
// 1.2 code has no such step, and takes the bytes 80h..87h, ü and ä among them, for cursor commands.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "core/game_text.h"

namespace sk {

struct GermanTextResult {
    int records = 0;     // texts that changed
    int characters = 0;  // characters moved to the slot that draws them
    int words = 0;       // words of the script itself that were wrong or missing
};

// What is wrong in the release's own wording, on UTF-8 records: words its translators wrote for the old conversion, which did
// not reach the commands ("Yurück"), and the attribute lists that lost words. Returns how many; other text stays as it is.
int CorrectGermanWords(std::vector<BookRecord>* records);

// BOOKINT.ENC, MENUFONT.MMP and BOOKFONT.MMP of the German text, as the release has them, rewritten for the 1.2 code; other
// files in the map are not touched. All or nothing: on failure (damaged or already converted files) the map stays as it was.
bool CorrectGermanFiles(std::map<std::string, std::string>* files, GermanTextResult* result, std::string* error);

// The same three files of an installed German edition, read from its CD/DATA/GROUP24 and corrected in memory; nothing is written.
// It fails when PATCH already holds one of them: the game prefers that file, and so does this program.
bool ReadCorrectedGermanText(const std::filesystem::path& game_dir, std::map<std::string, std::string>* files,
                             GermanTextResult* result, std::string* error);

}  // namespace sk
