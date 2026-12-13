#include "core/script_fixes.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

#include "core/ini.h"
#include "core/sha256.h"

namespace sk {
namespace {

constexpr size_t kGroupEntry = 22;
constexpr uint32_t kMaxGroupEntries = 4096;

std::string Upper(std::string text) {
    for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

std::string Lower(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

uint32_t Rd32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

bool ParseSized(const std::string& text, long long* size, std::string* sha256) {
    const size_t bar = text.find('|');
    if (bar == std::string::npos) return false;
    try {
        *size = std::stoll(text.substr(0, bar));
    } catch (...) {
        return false;
    }
    *sha256 = Lower(text.substr(bar + 1));
    return *size > 0 && sha256->size() == 64;
}

bool ParseHex(const std::string& text, std::vector<uint8_t>* out) {
    if (text.empty() || text.size() % 2) return false;
    for (size_t i = 0; i < text.size(); i += 2) {
        unsigned value = 0;
        for (size_t k = 0; k < 2; ++k) {
            const int c = std::tolower(static_cast<unsigned char>(text[i + k]));
            if (!std::isxdigit(c)) return false;
            value = value * 16 + static_cast<unsigned>(std::isdigit(c) ? c - '0' : c - 'a' + 10);
        }
        out->push_back(static_cast<uint8_t>(value));
    }
    return true;
}

bool ParseEdits(const std::string& text, std::vector<ByteEdit>* edits) {
    std::istringstream stream(text);
    std::string item;
    while (std::getline(stream, item, ';')) {
        const size_t colon = item.find(':');
        if (colon == std::string::npos) return false;
        ByteEdit edit;
        try {
            edit.offset = static_cast<uint32_t>(std::stoul(item.substr(0, colon)));
        } catch (...) {
            return false;
        }
        if (!ParseHex(item.substr(colon + 1), &edit.bytes)) return false;
        edits->push_back(std::move(edit));
    }
    return !edits->empty();
}

std::string Hash(const std::vector<uint8_t>& bytes) { return Sha256Hex(bytes.data(), bytes.size()); }

}

std::vector<ScriptFix> ParseScriptFixes(const std::string& catalog_text) {
    std::vector<ScriptFix> fixes;
    IniFile ini;
    ini.LoadText(catalog_text);
    for (const std::string& section : ini.Sections()) {
        if (!ini.Has(section, "script")) continue;
        ScriptFix fix;
        fix.name = Upper(ini.Get(section, "script"));
        fix.group = ini.Get(section, "group");
        if (fix.name.empty() || fix.group.empty() || !ParseSized(ini.Get(section, "from"), &fix.from_size, &fix.from_sha256) ||
            !ParseSized(ini.Get(section, "to"), &fix.to_size, &fix.to_sha256) || !ParseEdits(ini.Get(section, "edits"), &fix.edits))
            continue;
        fixes.push_back(std::move(fix));
    }
    return fixes;
}

const std::vector<ScriptFix>& KnownScriptFixes() {
    static const std::vector<ScriptFix> fixes = ParseScriptFixes(CatalogText());
    return fixes;
}

const ScriptFix* FindScriptFix(const std::string& name) {
    const std::string wanted = Upper(name);
    for (const ScriptFix& fix : KnownScriptFixes())
        if (fix.name == wanted) return &fix;
    return nullptr;
}

bool ApplyScriptFix(const ScriptFix& fix, const std::vector<uint8_t>& original, std::vector<uint8_t>* fixed, std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = fix.name + ": " + why;
        fixed->clear();
        return false;
    };
    if (static_cast<long long>(original.size()) != fix.from_size || Hash(original) != fix.from_sha256)
        return fail("not the release's original script");
    std::vector<uint8_t> out = original;
    uint64_t previous_end = 0;
    for (const ByteEdit& edit : fix.edits) {
        const uint64_t end = static_cast<uint64_t>(edit.offset) + edit.bytes.size();
        if (edit.offset < previous_end || edit.offset > out.size() || end > static_cast<uint64_t>(fix.to_size))
            return fail("an edit lies outside the script");
        if (end > out.size()) out.resize(static_cast<size_t>(end));
        std::copy(edit.bytes.begin(), edit.bytes.end(), out.begin() + edit.offset);
        previous_end = end;
    }
    if (static_cast<long long>(out.size()) != fix.to_size || Hash(out) != fix.to_sha256)
        return fail("the result is not the 1.2 script");
    *fixed = std::move(out);
    return true;
}

bool ReadGroupMember(const SourceFile& group, const std::string& name, std::vector<uint8_t>* out, std::string* error) {
    const auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::vector<uint8_t> head;
    if (!group.found || !group.Read(0, 2, &head)) return fail("cannot read the group of " + name);
    const uint32_t count = head[0] | head[1] << 8;
    std::vector<uint8_t> directory;
    if (count == 0 || count > kMaxGroupEntries || 2 + kGroupEntry * count > static_cast<uint64_t>(group.size) ||
        !group.Read(2, kGroupEntry * count, &directory))
        return fail("the group of " + name + " has no directory");
    const std::string wanted = Upper(name);
    uint64_t start = UINT64_MAX;
    std::vector<uint64_t> starts;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* entry = directory.data() + kGroupEntry * i;
        const uint64_t at = Rd32(entry + 14);
        starts.push_back(at);
        if (Upper(std::string(reinterpret_cast<const char*>(entry), strnlen(reinterpret_cast<const char*>(entry), 13))) == wanted) start = at;
    }
    const uint64_t size = static_cast<uint64_t>(group.size);
    if (start == UINT64_MAX || start >= size) return fail(name + " is not in its group");
    uint64_t end = size;
    for (const uint64_t at : starts)
        if (at > start && at < end) end = at;
    if (!group.Read(start, static_cast<size_t>(end - start), out)) return fail("cannot read " + name);
    return true;
}

const char* ScriptStateName(ScriptState state) {
    switch (state) {
    case ScriptState::kCurrent: return "in the release";
    case ScriptState::kLoose: return "official patch file";
    case ScriptState::kDerived: return "made from the release's own script";
    case ScriptState::kUnknown: return "unknown revision";
    }
    return "";
}

std::vector<ScriptCheck> CheckScriptFixes(const GameVersion& version, SourceSet* sources) {
    std::vector<ScriptCheck> checks;
    for (const std::string& name : version.script_fixes) {
        ScriptCheck check;
        check.fix = FindScriptFix(name);
        if (!check.fix) {
            check.error = name + " has no script fix in the catalog";
            checks.push_back(std::move(check));
            continue;
        }
        const ScriptFix& fix = *check.fix;
        // The 1.2 code reads a loose PATCH\<name> on disk before its group's copy, so a wrong one there is never ignored.
        const SourceFile loose = sources->Find(fix.patch_path());
        const bool loose_ok = loose.found && loose.size == fix.to_size && sources->Hash(fix.patch_path()) == fix.to_sha256;
        if (loose.found && loose.OnDisk() && !loose_ok) {
            check.error = "PATCH\\" + fix.name + " is not the official 1.2 script";
            checks.push_back(std::move(check));
            continue;
        }
        std::vector<uint8_t> member;
        std::string read_error;
        const bool read = ReadGroupMember(sources->Find(fix.group), fix.name, &member, &read_error);
        const std::string member_hash = read ? Hash(member) : std::string();
        std::vector<uint8_t> fixed;
        if (read && static_cast<long long>(member.size()) == fix.to_size && member_hash == fix.to_sha256) {
            check.state = ScriptState::kCurrent;
        } else if (loose_ok && loose.OnDisk()) {
            check.state = ScriptState::kLoose;
            check.file = loose;
        } else if (read && ApplyScriptFix(fix, member, &fixed, nullptr)) {
            check.state = ScriptState::kDerived;
            check.file.size = static_cast<long long>(fixed.size());
            check.file.known_sha256 = fix.to_sha256;
            check.file.bytes = std::make_shared<const std::vector<uint8_t>>(std::move(fixed));
            check.file.found = true;
        } else if (loose_ok) {
            check.state = ScriptState::kLoose;
            check.file = loose;
        } else {
            check.error = read ? fix.name + " in " + fix.group + " is a revision this program does not know (SHA-256 " + member_hash + ")"
                               : read_error;
        }
        checks.push_back(std::move(check));
    }
    return checks;
}

}
