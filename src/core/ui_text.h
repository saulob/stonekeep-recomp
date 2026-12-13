// The text of the program's own interface (launcher, F10 menu, Map & Objectives panel): English text mapped to the
// language of the Gameplay > Language setting. Drawing code keeps its English literals and calls Tr; a text without a row
// is shown as it is. assets/translations/<language>.interface.txt: `English<TAB>translation` per line (\n, \t, \\ and \s
// for a space escaped);`Phrase::English` rows are fragments of messages built at run time (a path or a number between known words).
#pragma once

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace sk {

constexpr char kInterfaceHeader[] = "# Stonekeep Recompiled interface text 1";
constexpr char kPhrasePrefix[] = "Phrase::";

struct InterfaceRow {
    std::string english;
    std::string text;
};

struct InterfaceText {
    std::vector<InterfaceRow> rows;
    std::vector<InterfaceRow> phrases;
};

std::string FormatInterfaceText(const InterfaceText& text);
bool ParseInterfaceText(const std::string& data, InterfaceText* out, std::string* error);
bool HasEmbeddedInterface(const std::string& language);
bool LoadEmbeddedInterface(const std::string& language, InterfaceText* out, std::string* error);

// The `%` conversions of a format in order (for checking that a translation keeps its arguments).
std::string FormatConversions(const std::string& format);

// Safe to call from any thread; a change shows from the next call. A language without a table shows English.
void SetUiLanguage(const std::string& language);
std::string UiLanguage();

// The text of a language other than the UI's; `found` tells whether the language has a row for it (the English text comes
// back otherwise).
std::string TrIn(const std::string& language, const std::string& english, bool* found = nullptr);

// The result outlives the call. A text with no row, or in English, comes back as it was given.
const char* Tr(const char* english);
std::string Tr(const std::string& english);
// A message with known phrases inside it, each replaced on its own, the longest first.
std::string TrMessage(const std::string& english);

// The translated format filled in; the arguments keep the English order.
template <typename... Args>
std::string TrFormat(const char* english_format, Args... args) {
    const char* format = Tr(english_format);
    const int size = std::snprintf(nullptr, 0, format, args...);
    std::string text(size > 0 ? static_cast<size_t>(size) : 0, '\0');
    if (size > 0) std::snprintf(text.data(), text.size() + 1, format, args...);
    return text;
}

}  // namespace sk
