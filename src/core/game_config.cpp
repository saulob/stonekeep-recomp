#include "core/game_config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>
#include <vector>

namespace sk {
namespace {

std::string KeyOf(const std::string& line) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) return {};
    std::string key = line.substr(0, eq);
    key.erase(std::remove_if(key.begin(), key.end(), [](unsigned char c) { return std::isspace(c); }), key.end());
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return key;
}

struct Pending {
    const char* key;
    int value;
    bool written = false;
};

} // namespace

std::string RewriteConfig(const std::string& text, const GameOptions& options) {
    std::vector<Pending> pending;
    if (options.music >= 0) pending.push_back({"music_vol", std::min(options.music, 9)});
    if (options.sfx >= 0) pending.push_back({"sfx_vol", std::min(options.sfx, 9)});
    if (options.mouse >= 0) pending.push_back({"mouse_sen", std::min(options.mouse, 9)});

    const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string key = KeyOf(line);
        for (Pending& p : pending)
            if (key == p.key) {
                line = std::string(p.key) + "=" + std::to_string(p.value);
                p.written = true;
            }
        out += line + eol;
    }
    for (const Pending& p : pending)
        if (!p.written) out += std::string(p.key) + "=" + std::to_string(p.value) + eol;
    return out;
}

bool UpdateGameConfig(const std::filesystem::path& game_dir, const GameOptions& options, std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    const std::filesystem::path named = game_dir.has_filename() ? game_dir : game_dir.parent_path();
    const std::filesystem::path name = named.filename();
    if (game_dir.empty() || name.empty() || name == "." || name == "..") return fail("no game folder");
    std::error_code ec;
    if (!std::filesystem::is_directory(game_dir, ec)) return fail("the game folder does not exist");
    const std::filesystem::path config = game_dir / "CONFIG";
    if (!std::filesystem::is_regular_file(config, ec)) return fail("the game folder has no CONFIG");
    return UpdateGameConfigFile(config, config, options, error);
}

bool UpdateGameConfigFile(const std::filesystem::path& config, const std::filesystem::path& seed, const GameOptions& options,
                          std::string* error) {
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    std::error_code ec;
    const bool has_config = std::filesystem::is_regular_file(config, ec);
    const std::filesystem::path& source = has_config ? config : seed;
    if (!std::filesystem::is_regular_file(source, ec)) return fail("there is no CONFIG to start from");

    std::string text;
    {
        std::ifstream in(source, std::ios::binary);
        if (!in) return fail("CONFIG cannot be read");
        std::ostringstream all;
        all << in.rdbuf();
        text = all.str();
    }
    const std::string updated = RewriteConfig(text, options);
    if (updated == text) return true;

    std::filesystem::create_directories(config.parent_path(), ec);
    std::filesystem::path temporary = config;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << updated;
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(temporary, ec);
            return fail("CONFIG.tmp cannot be written");
        }
    }
    std::filesystem::rename(temporary, config, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        return fail("CONFIG cannot be replaced");
    }
    return true;
}

} // namespace sk
