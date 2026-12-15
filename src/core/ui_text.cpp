#include "core/ui_text.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>

#include "common/sk_l10n.h"
#include "core/text_language.h"

namespace sk {

namespace {

std::string Escaped(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

std::string Unescaped(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            const char c = text[++i];
            out.push_back(c == 'n' ? '\n' : c == 't' ? '\t' : c == 's' ? ' ' : c);
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

struct Table {
    InterfaceText text;
    std::unordered_map<std::string_view, const std::string*> index;
    std::vector<const InterfaceRow*> phrases;  // longest first
};

std::mutex g_mutex;
std::map<std::string, std::unique_ptr<Table>> g_tables;
std::atomic<const Table*> g_current{nullptr};
std::string g_language = SK_L10N_ENGLISH;

std::unique_ptr<Table> BuildTable(InterfaceText text) {
    auto table = std::make_unique<Table>();
    table->text = std::move(text);
    for (const InterfaceRow& row : table->text.rows) table->index.emplace(row.english, &row.text);
    for (const InterfaceRow& phrase : table->text.phrases) table->phrases.push_back(&phrase);
    std::stable_sort(table->phrases.begin(), table->phrases.end(),
                     [](const InterfaceRow* a, const InterfaceRow* b) { return a->english.size() > b->english.size(); });
    return table;
}

bool IsLetter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

}  // namespace

std::string FormatInterfaceText(const InterfaceText& text) {
    std::string out = std::string(kInterfaceHeader) + "\n";
    for (const InterfaceRow& row : text.rows) out += Escaped(row.english) + "\t" + Escaped(row.text) + "\n";
    for (const InterfaceRow& row : text.phrases) out += kPhrasePrefix + Escaped(row.english) + "\t" + Escaped(row.text) + "\n";
    return out;
}

bool ParseInterfaceText(const std::string& data, InterfaceText* out, std::string* error, const char* header) {
    *out = {};
    size_t at = 0;
    bool first = true;
    std::map<std::string, bool> seen;
    while (at < data.size()) {
        size_t end = data.find('\n', at);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line != header) return (*error = "not an interface text file"), false;
            continue;
        }
        if (line.empty()) continue;
        const size_t tab = line.find('\t');
        if (tab == std::string::npos || tab == 0 || tab + 1 >= line.size()) return (*error = "an interface text line is malformed"), false;
        std::string english = Unescaped(line.substr(0, tab)), text = Unescaped(line.substr(tab + 1));
        if (!sk_utf8_valid(english.data(), english.size()) || !sk_utf8_valid(text.data(), text.size()))
            return (*error = "an interface text line is not UTF-8"), false;
        const bool phrase = english.compare(0, sizeof(kPhrasePrefix) - 1, kPhrasePrefix) == 0;
        if (phrase) english.erase(0, sizeof(kPhrasePrefix) - 1);
        if (english.empty() || seen.count((phrase ? "P:" : "R:") + english)) return (*error = "an interface text is empty or listed twice"), false;
        seen[(phrase ? "P:" : "R:") + english] = true;
        (phrase ? out->phrases : out->rows).push_back({english, text});
    }
    if (first || out->rows.empty()) return (*error = "the interface text is empty"), false;
    return true;
}

bool HasEmbeddedInterface(const std::string& language) {
    std::string unused;
    return EmbeddedTranslation(language + ".interface.txt", &unused);
}

std::string InterfaceLanguageFor(const std::string& game_text) {
    return game_text == "pt-BR" ? "pt-BR" : SK_L10N_ENGLISH;
}

static bool LoadEmbeddedRows(const std::string& name, const char* header, InterfaceText* out, std::string* error) {
    std::string data;
    if (!EmbeddedTranslation(name, &data)) return (*error = name + " is not part of the program"), false;
    return ParseInterfaceText(data, out, error, header);
}

bool LoadEmbeddedInterface(const std::string& language, InterfaceText* out, std::string* error) {
    return LoadEmbeddedRows(language + ".interface.txt", kInterfaceHeader, out, error);
}

bool LoadEmbeddedMessages(const std::string& language, InterfaceText* out, std::string* error) {
    return LoadEmbeddedRows(language + ".messages.txt", kMessagesHeader, out, error);
}

std::string FormatConversions(const std::string& format) {
    std::string out;
    for (size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        if (i + 1 < format.size() && format[i + 1] == '%') {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < format.size() && !std::isalpha(static_cast<unsigned char>(format[j]))) ++j;
        while (j < format.size() && (format[j] == 'l' || format[j] == 'h' || format[j] == 'z' || format[j] == 'j' || format[j] == 't') && j + 1 < format.size() &&
               std::isalpha(static_cast<unsigned char>(format[j + 1])))
            ++j;
        out += format.substr(i + 1, j - i);
        out.push_back(',');
        i = j;
    }
    return out;
}

static const Table* TableFor(const std::string& name, const char* header) {
    auto found = g_tables.find(name);
    if (found == g_tables.end()) {
        InterfaceText text;
        std::string error;
        if (!LoadEmbeddedRows(name, header, &text, &error)) return nullptr;
        found = g_tables.emplace(name, BuildTable(std::move(text))).first;
    }
    return found->second.get();
}

void SetUiLanguage(const std::string& language) {
    std::lock_guard<std::mutex> lock(g_mutex);
    static bool chosen = false;
    if (chosen && language == g_language) return;
    chosen = true;
    g_language = language;
    g_current = language == SK_L10N_ENGLISH ? nullptr : TableFor(language + ".interface.txt", kInterfaceHeader);
}

std::string GameMessage(const std::string& language, const std::string& english, bool* found) {
    const Table* table;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        table = TableFor(language + ".messages.txt", kMessagesHeader);
    }
    std::string text = english;
    bool translated = false;
    if (table) {
        const auto row = table->index.find(english);
        translated = row != table->index.end();
        if (translated) text = *row->second;
    }
    if (found) *found = translated;
    return text;
}

std::string UiLanguage() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_language;
}

const char* Tr(const char* english) {
    const Table* table = g_current;
    if (!english || !table) return english;
    const auto row = table->index.find(english);
    return row == table->index.end() ? english : row->second->c_str();
}

std::string Tr(const std::string& english) { return Tr(english.c_str()); }

std::string TrMessage(const std::string& english) {
    const Table* table = g_current;
    if (!table || table->phrases.empty()) return english;
    std::string out;
    for (size_t i = 0; i < english.size();) {
        const InterfaceRow* best = nullptr;
        for (const InterfaceRow* phrase : table->phrases) {
            const std::string& key = phrase->english;
            if (english.compare(i, key.size(), key) != 0) continue;
            if (IsLetter(key.front()) && i > 0 && IsLetter(english[i - 1])) continue;
            best = phrase;
            break;
        }
        if (best) {
            out += best->text;
            i += best->english.size();
        } else {
            out += english[i++];
        }
    }
    return out;
}

}  // namespace sk
