#include <cstdio>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

#include "core/discovery.h"
#include "core/edition_diagnostics.h"
#include "core/game_version.h"
#include "core/install.h"
#include "core/paths.h"
#include "core/sha256.h"

namespace {

std::vector<std::string> Arguments(int argc, char** argv) {
#ifdef _WIN32
    (void)argc;
    (void)argv;
    int count = 0;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
    std::vector<std::string> out;
    if (!wide) return out;
    for (int i = 0; i < count; ++i) {
        int size = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string value(size > 1 ? static_cast<size_t>(size - 1) : 0, '\0');
        if (size > 1) WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, value.data(), size, nullptr, nullptr);
        out.push_back(std::move(value));
    }
    LocalFree(wide);
    return out;
#else
    std::vector<std::string> out;
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    return out;
#endif
}


const char* Cell(const std::string& text) { return text.empty() ? "-" : text.c_str(); }

std::string Joined(const std::vector<std::string>& items) {
    std::string out;
    for (const std::string& item : items) out += (out.empty() ? "" : ",") + item;
    return out;
}

// A path as the player selected it: inside the archive, image or installer, not the temporary folder it was unpacked to.
std::string Shown(const sk::Candidate& candidate, const std::filesystem::path& path) {
    std::string text = sk::PathToUtf8(path);
    if (!candidate.media || !candidate.media->temporary) return text;
    const std::string temporary = sk::PathToUtf8(*candidate.media->temporary);
    if (text.rfind(temporary, 0) == 0) text = sk::PathToUtf8(candidate.media->original) + " >" + text.substr(temporary.size());
    return text;
}

void PrintCandidates(const sk::DiscoveryResult& found) {
    std::printf("searched: %s (%d folders%s%s%s)\n", sk::PathToUtf8(found.selected).c_str(), found.folders,
                found.depth_limit ? ", depth limit reached" : "", found.truncated ? ", folder limit reached" : "",
                found.unreadable ? ", some folders unreadable" : "");
    for (const sk::Candidate& candidate : found.candidates) {
        std::printf("candidate: %s | %s | %s | exe %s | text %s | voices %s | depth %d | original %s | prepared %s | "
                    "patch %s | cd %s | patch source %s | %s\n",
                    sk::StateLabel(candidate.state), sk::CandidateLocation(candidate).c_str(),
                    Cell(sk::CandidateTitle(candidate)),
                    candidate.check.exe_path.empty() ? "-" : Shown(candidate, candidate.check.exe_path).c_str(),
                    Cell(candidate.check.text_language), Cell(candidate.check.voice_language), candidate.depth,
                    Cell(candidate.check.version_number), Cell(candidate.check.prepared_version),
                    candidate.check.patch_needed ? "added by import" : "in the files",
                    candidate.disc.empty() ? "folder" : Shown(candidate, candidate.disc).c_str(),
                    candidate.patch.empty() ? "-" : sk::PathToUtf8(candidate.patch).c_str(),
                    candidate.cd_only ? "CD alone" : "installation");
        if (!candidate.reason.empty()) std::printf("  reason: %s\n", candidate.reason.c_str());
    }
}

// The one installation to use: --edition and --root (a folder name, or the end of its path) pick among several, and
// --cd-alone keeps only CDs imported without a hard-disk installation.
bool PathEndsWith(const std::filesystem::path& path, const std::string& tail) {
    const std::string text = sk::PathToUtf8(path);
    return text.size() >= tail.size() && text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}

// Names the filtered folder's own state: the whole search would lead with an unrelated installation.
std::string DescribeNoMatch(const sk::DiscoveryResult& found, const std::string& root) {
    std::string text = "no ready installation matches the requested edition and folder";
    for (const sk::Candidate& candidate : found.candidates) {
        if (root.empty() || !PathEndsWith(candidate.root, root)) continue;
        text += "; " + sk::CandidateLocation(candidate) + ": " + sk::StateLabel(candidate.state) + ". " + candidate.reason;
    }
    return text;
}

const sk::Candidate* PickCandidate(const sk::DiscoveryResult& found, const std::string& edition, const std::string& root,
                                   bool cd_alone) {
    const std::vector<const sk::Candidate*> ready = sk::ReadyCandidates(found);
    std::vector<const sk::Candidate*> chosen;
    for (const sk::Candidate* candidate : ready) {
        if (!edition.empty() && candidate->check.version_id != edition) continue;
        if (!root.empty() && !PathEndsWith(candidate->root, root)) continue;
        if (cd_alone && !candidate->cd_only) continue;
        chosen.push_back(candidate);
    }
    if (chosen.size() == 1) return chosen.front();
    PrintCandidates(found);
    const bool filtered = !edition.empty() || !root.empty() || cd_alone;
    if (!chosen.empty()) std::printf("error: %zu installations are ready; pass --edition <id> or --root <folder>\n", chosen.size());
    else if (filtered && !found.candidates.empty()) std::printf("error: %s\n", DescribeNoMatch(found, root).c_str());
    else std::printf("error: %s\n", sk::DescribeNoInstallation(found).c_str());
    return nullptr;
}

// Every file of a prepared installation as "sha256 size path", paths sorted bytewise with "/" separators, then one digest of
// the listing: the same bytes give the same digest on every platform. install.ini is skipped: it holds the import time.
int PrintManifest(const std::filesystem::path& folder) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        std::fprintf(stderr, "--manifest needs a folder\n");
        return 2;
    }
    std::vector<std::pair<std::string, std::filesystem::path>> files;
    for (std::filesystem::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string relative = sk::PathToUtf8(it->path().lexically_relative(folder));
        if (relative == "install.ini") continue;
        files.emplace_back(std::move(relative), it->path());
    }
    if (ec) {
        std::fprintf(stderr, "manifest: the folder could not be read: %s\n", ec.message().c_str());
        return 1;
    }
    for (auto& entry : files) std::replace(entry.first.begin(), entry.first.end(), '\\', '/');
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    sk::Sha256Stream listing;
    long long bytes = 0;
    for (const auto& entry : files) {
        std::string hash, error;
        if (!sk::Sha256File(entry.second, &hash, &error)) {
            std::fprintf(stderr, "manifest: %s: %s\n", entry.first.c_str(), error.c_str());
            return 1;
        }
        const long long size = static_cast<long long>(std::filesystem::file_size(entry.second, ec));
        bytes += size;
        const std::string line = hash + " " + std::to_string(size) + " " + entry.first + "\n";
        std::fputs(line.c_str(), stdout);
        listing.Update(reinterpret_cast<const uint8_t*>(line.data()), line.size());
    }
    std::printf("manifest: %s files=%zu bytes=%lld\n", listing.Finish().c_str(), files.size(), bytes);
    return 0;
}

}

int main(int argc, char** argv) {
    std::vector<std::string> args = Arguments(argc, argv);
    std::filesystem::path source;
    std::filesystem::path install;
    std::filesystem::path import_to;
    std::filesystem::path staging;
    std::filesystem::path discover;
    std::string edition;
    std::string root_filter;
    std::filesystem::path manifest;
    sk::DiscoveryOptions discovery;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "--source" && i + 1 < args.size()) source = sk::PathFromUtf8(args[++i]);
        else if (arg == "--install" && i + 1 < args.size()) install = sk::PathFromUtf8(args[++i]);
        else if (arg == "--import-to" && i + 1 < args.size()) import_to = sk::PathFromUtf8(args[++i]);
        else if (arg == "--staging" && i + 1 < args.size()) staging = sk::PathFromUtf8(args[++i]);
        else if (arg == "--discover" && i + 1 < args.size()) discover = sk::PathFromUtf8(args[++i]);
        else if (arg == "--edition" && i + 1 < args.size()) edition = args[++i];
        else if (arg == "--root" && i + 1 < args.size()) root_filter = args[++i];
        else if (arg == "--manifest" && i + 1 < args.size()) manifest = sk::PathFromUtf8(args[++i]);
        else if (arg == "--no-official-patch") discovery.official_patch = false;
        else if (arg == "--cd-alone") discovery.cd_alone = true;
        else if (arg == "--diagnose") discovery.diagnostics = true;
    }
    if (!manifest.empty()) return PrintManifest(manifest);
    if (source.empty() && install.empty() && discover.empty()) {
        std::fprintf(stderr,
                     "usage: stonekeep_validate --discover <file or folder> | --source <file or folder> [--edition <id>] [--root <folder>] [--import-to <dir>] | "
                     "--install <imported folder> | --manifest <imported folder>\n"
                     "  --discover only reads the folder and lists every installation found in it (up to %d levels)\n"
                     "  --no-official-patch ignores Interplay's patch archives and extracted patch folders in the selection\n"
                     "  --diagnose prints the edition diagnostics (sizes and SHA-256 of every catalog file) of what cannot be imported\n"
                     "  --cd-alone imports a CD folder or image as a CD alone, as its installer would, even beside an installation\n",
                     sk::kDiscoveryDepth);
        return 2;
    }
    if (!discover.empty()) {
        const sk::DiscoveryResult found = sk::DiscoverInstallations(discover, discovery);
        PrintCandidates(found);
        for (const std::string& line : sk::EditionDiagnosticsBlock(found, 1, "validate")) std::printf("%s\n", line.c_str());
        const size_t ready = sk::ReadyCandidates(found).size();
        std::printf("ready: %zu\n", ready);
        if (ready == 0) std::printf("error: %s\n", sk::DescribeNoInstallation(found).c_str());
        return ready > 0 ? 0 : 1;
    }
    const sk::Candidate* picked = nullptr;
    sk::DiscoveryResult found;
    if (!source.empty()) {
        discovery.scan_repack = edition.empty() || edition == "repack-ru";
        found = sk::DiscoverInstallations(source, discovery);
        for (const std::string& line : sk::EditionDiagnosticsBlock(found, 1, "validate")) std::printf("%s\n", line.c_str());
        picked = PickCandidate(found, edition, root_filter, discovery.cd_alone);
        if (!picked) return 1;
        source = picked->root;
    }
    if (!import_to.empty()) {
        if (source.empty()) {
            std::fprintf(stderr, "--import-to needs --source\n");
            return 2;
        }
        sk::ImportOptions options;
        options.source = source;
        options.media = picked->media;
        options.cd_root = picked->cd_root;
        options.disc = picked->disc;
        options.patch = picked->patch;
        options.cd_only = picked->cd_only;
        options.destination = import_to;
        options.staging_root = staging;
        int last_percent = -1;
        sk::ImportResult result = sk::ImportGame(
            options,
            [&](long long done, long long total, const std::string& current) {
                int percent = total > 0 ? static_cast<int>(done * 100 / total) : 0;
                if (percent / 5 != last_percent / 5) {
                    last_percent = percent;
                    std::printf("%3d%% %s\n", percent, current.c_str());
                    std::fflush(stdout);
                }
            },
            nullptr);
        std::printf("import ok: %s\n", result.ok ? "yes" : "no");
        std::printf("version: %s\n", result.version_name.c_str());
        std::printf("original: %s prepared: %s\n", Cell(result.original_version), Cell(result.prepared_version));
        std::printf("official patch added: %s\n", result.patch_applied ? "yes" : "no");
        std::printf("scripts made from the release: %s\n", Cell(Joined(result.scripts_derived)));
        std::printf("cd extracted from image: %s\n", result.cd_extracted ? "yes" : "no");
        std::printf("hard-disk files made from the CD: %s\n", result.hd_from_cd ? "yes" : "no");
        std::printf("files: %lld\n", result.files);
        std::printf("bytes: %lld\n", result.bytes);
        if (!result.error.empty()) std::printf("error: %s\n", result.error.c_str());
        return result.ok ? 0 : 1;
    }
    sk::InstallCheck check = picked ? picked->check : sk::ValidateInstalled(install);
    if (picked) std::printf("source: %s\n", sk::PathToUtf8(picked->root).c_str());
    std::printf("ok: %s\n", check.ok ? "yes" : "no");
    std::printf("version: %s\n", check.version_name.c_str());
    std::printf("id: %s\n", check.version_id.c_str());
    std::printf("SK.EXE SHA-256: %s\n", check.exe_sha256.c_str());
    std::printf("executable: %s\n", Cell(check.exe));
    std::printf("code SHA-256: %s\n", Cell(check.code_sha256));
    std::printf("runs as: %s\n", Cell(check.run_as));
    std::printf("scripts made from the release: %s\n", Cell(Joined(check.scripts_derived)));
    std::printf("hard-disk files made from the CD: %s\n", check.hd_from_cd ? "yes" : "no");
    if (!check.error.empty()) std::printf("error: %s\n", check.error.c_str());
    for (const std::string& missing : check.missing) std::printf("missing: %s\n", missing.c_str());
    return check.ok ? 0 : 1;
}
