#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>

// The pages of the first four lines the task names, as each edition's own VOICES defines them (the German and French
// texts break the lines differently). STONEKEEP_VOICES_EDITION names the edition; English, Brazilian Portuguese and the
// retail CD share one table.
inline const uint32_t* VoicePagesOfTheEdition() {
    static const uint32_t kEnglish[4] = {2, 2, 2, 3}, kFrench[4] = {2, 2, 2, 2}, kGerman[4] = {2, 3, 2, 3};
    const char* edition = std::getenv("STONEKEEP_VOICES_EDITION");
    if (edition && !std::strcmp(edition, "gog-fr")) return kFrench;
    if (edition && !std::strcmp(edition, "gog-de")) return kGerman;
    return kEnglish;
}
