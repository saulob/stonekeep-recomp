#include "text_setup.h"

#include <cstring>
#include <map>
#include <system_error>
#include <utility>

#include "common/sk_l10n.h"
#include "core/french_text.h"
#include "core/game_version.h"
#include "core/german_text.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/text_language.h"

namespace sk {
namespace {

VirtualFileTable g_files;

void* FileOpen(const char* path, uint64_t* size) { return g_files.Open(path, size); }

long FileRead(void* file, uint64_t offset, void* buf, uint32_t n) {
    return VirtualFileTable::Read(static_cast<VirtualFileTable::Handle*>(file), offset, buf, n);
}

void FileClose(void* file) { VirtualFileTable::Close(static_cast<VirtualFileTable::Handle*>(file)); }

int FileSize(const char* path, uint64_t* size) { return g_files.Size(path, size); }

int FileList(const char* dir, unsigned index, char name[16], uint64_t* size) {
    std::string listed;
    if (!g_files.List(dir, index, &listed, size) || listed.size() > 12) return 0;
    std::memcpy(name, listed.c_str(), listed.size() + 1);
    return 1;
}

const dos32_virtual_files kFiles = {FileOpen, FileRead, FileClose, FileSize, FileList};

const char* LanguageName(const std::string& code) {
    const sk_l10n_language_t* language = sk_l10n_language(code.c_str());
    return language ? language->name : code.c_str();
}

// The book script, book fonts and sprites of a language, composed from the release's own GROUP24 resources; the game finds
// them as loose PATCH files.
bool ComposeGameText(const std::filesystem::path& game_dir, const std::string& language,
                     std::map<std::string, std::string>* files, GameTextResult* result, std::string* error) {
    EmbeddedGameText text;
    std::map<std::string, std::string> installed;
    std::vector<std::string> names = {kBookResource};
    for (const char* name : kFontResources) names.push_back(name);
    for (const char* name : kSpriteResources) names.push_back(name);
    const std::filesystem::path group = ResolveNoCase(game_dir, "CD/DATA/GROUP24");
    if (!LoadEmbeddedGameText(language, &text, error)) return false;
    for (const std::string& name : names)
        if (!ReadGroupResource(group, name, &installed[name], nullptr, error)) return false;
    return ComposeGameFiles(language, text, installed, files, result, error);
}

void AddPatchFiles(const std::filesystem::path& game_dir, std::map<std::string, std::string>* contents, VirtualFileTable* files) {
    for (auto& [resource, bytes] : *contents) {
        ComposedFile loose;
        loose.AddBytes(std::move(bytes));
        files->Add(PathToUtf8(game_dir / "PATCH" / resource), std::move(loose));
    }
}

// A release's own book text as the 1.2 code can draw it, in place of the files on disk.
template <typename Result>
void ServeCorrectedText(const std::filesystem::path& game_dir, const std::string& language,
                        bool (*read)(const std::filesystem::path&, std::map<std::string, std::string>*, Result*, std::string*),
                        TextSetup* setup) {
    std::map<std::string, std::string> contents;
    Result result;
    std::string error;
    if (!read(game_dir, &contents, &result, &error)) {
        Log().Warn("text: the " + language + " book text is not corrected (" + error + "); the installed files are used as they are");
        return;
    }
    AddPatchFiles(game_dir, &contents, &g_files);
    setup->files = &kFiles;
    Log().Info("text: " + language + " book text corrected, " + std::to_string(result.records) + " records, " +
               std::to_string(result.characters) + " characters, " + std::to_string(result.words) + " words");
}

// The caption font in each copy of GROUP24 the game may read it from.
bool ServeCaptionFont(const std::filesystem::path& game_dir, const std::string& installed, const std::string& font,
                      VirtualFileTable* files, std::string* error) {
    for (const char* relative : {"DATA/GROUP24", "CD/DATA/GROUP24"}) {
        const std::filesystem::path group = ResolveNoCase(game_dir, relative);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(group, ec)) continue;
        ComposedFile with_font;
        if (!ComposeFont(group, installed, font, &with_font, error)) return false;
        files->Add(PathToUtf8(group), std::move(with_font));
    }
    return true;
}

// The French release's dialogue uses an i with diaeresis that its caption font leaves empty.
void CompleteCaptionFont(const std::filesystem::path& game_dir, const std::string& language, TextSetup* setup) {
    std::string installed, font, error;
    GlyphCells cells;
    const std::filesystem::path group = ResolveNoCase(game_dir, "CD/DATA/GROUP24");
    if (ReadGroupResource(group, "CCFONT.SCX", &installed, nullptr, &error) && ReadGlyphCells(installed, &cells, &error)) {
        GlyphCells completed = cells;
        AddGlyphSupplements(language, &completed);
        if (completed == cells) return;
        if (ApplyGlyphCells(installed, completed, &font, &error) && ServeCaptionFont(game_dir, installed, font, &g_files, &error)) {
            setup->files = &kFiles;
            return;
        }
    }
    Log().Warn("text: the " + std::string(LanguageName(language)) + " caption font is not completed (" + error + ")");
}

// The text and caption font of the chosen language, given to the game in place of the release's own: the voices, the
// lip-sync and the videos remain the release's. Every piece is checked before anything is served, so a failure leaves the
// release's own text.
bool ComposeTextFiles(const std::filesystem::path& game_dir, const std::string& language, TextSetup* setup) {
    EmbeddedText text;
    VoicesFile voices;
    VoicesTextResult result;
    VirtualFileTable files;
    std::string font, installed_font, error;
    const std::filesystem::path voices_path = ResolveNoCase(game_dir, "CD/DATA/VOICES");
    ComposedFile composed;
    bool ok = LoadEmbeddedText(language, &text, &error) && ReadVoices(voices_path, &voices, &error) &&
              ComposeVoices(voices_path, voices, text.pack, &composed, &result, &error) &&
              ReadGroupResource(ResolveNoCase(game_dir, "CD/DATA/GROUP24"), "CCFONT.SCX", &installed_font, nullptr, &error) &&
              ApplyGlyphCells(installed_font, text.glyphs, &font, &error);
    if (ok) files.Add(PathToUtf8(voices_path), std::move(composed));
    GameTextResult game_result;
    std::map<std::string, std::string> game_files;
    if (ok && HasEmbeddedGameText(language)) ok = ComposeGameText(game_dir, language, &game_files, &game_result, &error);
    const size_t game_file_count = game_files.size();
    const auto book = game_files.find(kBookResource);
    std::string composed_book = book != game_files.end() ? book->second : std::string();
    GermanTextResult german;
    FrenchTextResult french;
    if (ok && language == "de" && game_file_count) ok = CorrectGermanFiles(&game_files, &german, &error);
    if (ok && language == "fr" && game_file_count) ok = CorrectFrenchFiles(&game_files, &french, &error);
    AddPatchFiles(game_dir, &game_files, &files);
    ok = ok && ServeCaptionFont(game_dir, installed_font, font, &files, &error);
    if (!ok) {
        Log().Error("text: the " + std::string(LanguageName(language)) + " text cannot be used (" + error + "); the release's own text stays");
        return false;
    }
    Log().Info("text: " + std::string(LanguageName(language)) + ", " + std::to_string(result.replaced) + " of " +
               std::to_string(voices.entries.size()) + " dialogue entries; original audio retained");
    if (game_file_count)
        Log().Info("text: " + std::to_string(game_result.replaced) + " book records (" + std::to_string(game_result.kept) +
                   " keep the release's text), " + std::to_string(game_file_count) + " PATCH files");
    if (result.kept) Log().Warn("text: " + std::to_string(result.kept) + " entries keep the release's own text");
    for (const std::string& name : result.unencodable) Log().Warn("text: entry " + name + " holds a character its font lacks");
    g_files = std::move(files);
    setup->files = &kFiles;
    setup->composed_book = std::move(composed_book);
    setup->voices_index = "voiceshd." + language;
    return true;
}

}  // namespace

TextSetup SetUpText(const std::string& version_id, const std::string& chosen, const std::filesystem::path& game_dir) {
    g_files = VirtualFileTable();
    TextSetup setup;
    setup.edition_language = EditionLanguage(version_id);
    setup.language = ResolveLanguage(chosen, setup.edition_language);
    if (!chosen.empty() && chosen != kOriginalLanguage && !HasEmbeddedText(chosen))
        Log().Warn("text: " + chosen + " is not available; the release's own text is shown");
    if (setup.language != setup.edition_language && !ComposeTextFiles(game_dir, setup.language, &setup)) setup.language = setup.edition_language;
    if (setup.language == setup.edition_language) {
        Log().Info(std::string("text: ") + LanguageName(setup.language) + ", the release's own");
        if (setup.language == "de") ServeCorrectedText<GermanTextResult>(game_dir, "German", ReadCorrectedGermanText, &setup);
        if (setup.language == "fr") {
            ServeCorrectedText<FrenchTextResult>(game_dir, "French", ReadCorrectedFrenchText, &setup);
            CompleteCaptionFont(game_dir, setup.language, &setup);
        }
    }
    std::string book;
    std::vector<BookRecord> records;
    if (EmbeddedTranslation(setup.language + ".book.txt", &book) && ParseBookPack(book, &records, &setup.menu_error)) {
        if (setup.language == "de") CorrectGermanWords(&records);
        if (setup.language == "fr") CorrectFrenchWords(&records);
        setup.menu_labels = std::move(records);
    }
    return setup;
}

}  // namespace sk
