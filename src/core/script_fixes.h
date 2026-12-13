#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "core/game_version.h"
#include "core/source_files.h"

namespace sk {

struct ByteEdit {
    uint32_t offset = 0;
    std::vector<uint8_t> bytes;
};

// One script that Interplay's 1.2 patch replaced (WAHOOKA.S02, DOMBUR.S10): the 1.2 executable reads a loose
// PATCH\<name> before the copy inside its group, so a release whose group still holds the older script gets the 1.2
// script there, made from its own copy by `edits` (catalog section "script.<name>").
struct ScriptFix {
    std::string name;   // "WAHOOKA.S02"
    std::string group;  // "CD/DATA/GROUP02"
    long long from_size = 0;
    std::string from_sha256;
    long long to_size = 0;
    std::string to_sha256;
    std::vector<ByteEdit> edits;

    std::string patch_path() const { return "PATCH/" + name; }
};

const std::vector<ScriptFix>& KnownScriptFixes();
const ScriptFix* FindScriptFix(const std::string& name);
std::vector<ScriptFix> ParseScriptFixes(const std::string& catalog_text);

// All or nothing: `original` must be the fix's `from` script and the result its `to` script.
bool ApplyScriptFix(const ScriptFix& fix, const std::vector<uint8_t>& original, std::vector<uint8_t>* fixed, std::string* error);

// A resource of a group file (u16 count, then 22-byte entries: char name[13], u8, u32 offset, u32), read in place.
bool ReadGroupMember(const SourceFile& group, const std::string& name, std::vector<uint8_t>* out, std::string* error);

enum class ScriptState {
    kCurrent,  // the group already holds the 1.2 script
    kLoose,    // PATCH\<name> is the 1.2 script (the official patch, or an earlier import)
    kDerived,  // made from the group's older script
    kUnknown,  // neither: a revision this catalog does not know
};

struct ScriptCheck {
    const ScriptFix* fix = nullptr;
    ScriptState state = ScriptState::kUnknown;
    SourceFile file;  // what the import writes to PATCH\<name> (kLoose, kDerived)
    std::string error;
};

std::vector<ScriptCheck> CheckScriptFixes(const GameVersion& version, SourceSet* sources);
const char* ScriptStateName(ScriptState state);

}
