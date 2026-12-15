// The text of the program's own interface (launcher, F10 menu, Map & Objectives panel): English, or Brazilian Portuguese
// when the game's text is. Drawing code keeps its English literals and calls Tr; a text without a row is shown as it is.
// assets/translations/<language>.interface.txt: `English<TAB>translation` per line, with \n, \t, \\ and \s (a space)
// escaped; `Phrase::English` rows are fragments of messages built at run time. <language>.messages.txt holds the
// messages of the game's executable in the same format, one language per game text.
#pragma once

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace sk {

constexpr char kInterfaceHeader[] = "# Stonekeep Recompiled interface text 1";
constexpr char kMessagesHeader[] = "# Stonekeep Recompiled game messages 1";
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
bool ParseInterfaceText(const std::string& data, InterfaceText* out, std::string* error,
                        const char* header = kInterfaceHeader);
bool HasEmbeddedInterface(const std::string& language);
std::string InterfaceLanguageFor(const std::string& game_text);
bool LoadEmbeddedInterface(const std::string& language, InterfaceText* out, std::string* error);
bool LoadEmbeddedMessages(const std::string& language, InterfaceText* out, std::string* error);

// The `%` conversions of a format in order (for checking that a translation keeps its arguments).
std::string FormatConversions(const std::string& format);

// Safe to call from any thread; a change shows from the next call. A language without a table shows English.
void SetUiLanguage(const std::string& language);
std::string UiLanguage();

// A message of the game's executable in a game text language; `found` tells whether the language has it (the English
// text comes back otherwise).
std::string GameMessage(const std::string& language, const std::string& english, bool* found = nullptr);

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
