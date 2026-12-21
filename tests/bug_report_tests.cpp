// The Bug Report page's work without a window or a network: JSON, the service address, log choice, the privacy filter, the
// report and its preview, the client against a stand-in transport, My reports, the crash dump rules and the interface
// translation. Nothing here opens a connection; the Worker itself is tested in server/stonekeep-bug-reports.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "bug_report.h"
#include "bug_report_client.h"
#include "core/paths.h"
#include "core/ui_text.h"
#include "http_post.h"
#include "json_lite.h"
#include "log_scrubber.h"
#include "report_history.h"
#include "support/fixture_folder.h"

namespace fs = std::filesystem;
using namespace sk;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        ++g_checks;                                                                                                    \
        if (!(condition)) {                                                                                            \
            ++g_failures;                                                                                              \
            std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                          \
        }                                                                                                              \
    } while (0)

std::string Read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

void Write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(text.data(), std::streamsize(text.size()));
}

class TempFolder : public isolation::FixtureFolder {
public:
    TempFolder() : FixtureFolder("stonekeep-bug-report-test", STONEKEEP_SOURCE_DIR) {}
};

std::string Minidump(size_t size) {
    std::string out(size, '\x42');
    if (size >= 4) out.replace(0, 4, "MDMP");
    return out;
}

ReportFacts Facts() {
    ReportFacts facts;
    facts.project = "Stonekeep Recompiled";
    facts.launcher_version = "0.1.0";
    facts.build = "built Dec 10 2026 12:00:00";
    facts.game_build = "GOG.com English v1.2";
    facts.game_version = "1.2";
    facts.game_edition = "GOG.com";
    facts.original_language = "English";
    facts.text_language = "English";
    facts.voice_language = "English";
    facts.exe_sha256 = std::string(64, 'a');
    facts.operating_system = "Windows 11 (build 26200)";
    facts.cpu = "Intel(R) Core(TM) i9-14900";
    facts.gpu = "NVIDIA GeForce RTX 4070";
    facts.gpu_driver = "31.0.15.3623";
    facts.ram = "31.8 GiB";
    facts.resolution = "2560 x 1440";
    facts.dpi = "150% (144 DPI)";
    facts.renderer = "Enhanced";
    facts.render_resolution = "1920x1440";
    facts.filter = "Sharp";
    facts.audio = "SDL3";
    facts.gameplay = "Frame counter: Off";
    facts.cheats = "None";
    facts.navigation = "Compass: Off";
    facts.video_subtitles = "On";
    facts.skip_dialogue = "Off";
    facts.controller = "Controller: On; connected: None";
    return facts;
}

PrivateFacts Private() {
    PrivateFacts facts;
    facts.user_names = {"ana.silva"};
    facts.machine_names = {"DESKTOP-ANA7"};
    facts.profile_folders = {"C:\\Users\\ana.silva"};
    facts.install_folders = {"D:\\Games\\Stonekeep"};
    return facts;
}

GameLog LogOf(const fs::path& file) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    return {file, PathToUtf8(file.filename()), 0, ec ? 0 : size, LogActivity::kGameplay, LogRole::kNone};
}

void TestJson() {
    CHECK(json::Quote("hello") == "\"hello\"");
    CHECK(json::Quote("a\"b\\c") == "\"a\\\"b\\\\c\"");
    const auto parsed = json::Parse(json::Quote("caf\xC3\xA9"));
    CHECK(parsed && parsed->IsString() && parsed->string == "caf\xC3\xA9");
    CHECK(!json::Parse("1.5").has_value());
    CHECK(!json::Parse("{\"a\":1,}").has_value());
    CHECK(!json::Parse(std::string(128, '[') + std::string(128, ']')).has_value());
}

void TestEndpointAndHttp() {
    ServiceAddress address;
    CHECK(ParseServiceAddress("https://reports.example", address));
    CHECK(address.host == "reports.example" && address.port == 443 && address.path == "/");
    CHECK(ParseServiceAddress("https://reports.example:8443/v1/reports", address));
    CHECK(address.port == 8443 && address.path == "/v1/reports");
    CHECK(!ParseServiceAddress("http://insecure.example", address));
    CHECK(!ParseServiceAddress("https://user:pass@reports.example", address));
    CHECK(!ParseServiceAddress("https://reports.example?q=1", address));

    const ServiceEndpoint empty = ResolveEndpoint("", "");
    CHECK(!empty.configured());
    const ServiceEndpoint built = ResolveEndpoint("https://reports.example/", "");
    CHECK(built.configured() && built.url == "https://reports.example");
    const ServiceEndpoint override = ResolveEndpoint("https://built.example", "  https://override.example///  ");
    CHECK(override.configured() && override.url == "https://override.example");
    CHECK(!ResolveEndpoint("http://insecure.example", "").configured());
    CHECK(!ResolveEndpoint("https://reports.example/extra", "").configured());

    HttpReply reply;
    bool framed = false;
    CHECK(ParseHttpResponse("HTTP/1.1 201 Created\r\nContent-Length: 11\r\n\r\n{\"ok\":true}", reply, &framed));
    CHECK(reply.status == 201 && reply.body == "{\"ok\":true}" && framed);
    CHECK(ParseHttpResponse("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\n\r\n", reply, &framed));
    CHECK(reply.body == "hello world" && framed);
    CHECK(!ParseHttpResponse("not an http response", reply, &framed));
    CHECK(!ParseHttpResponse("HTTP/1.1 abc OK\r\n\r\n", reply, &framed));
}

void TestPrivacy() {
    PrivateFacts facts = Private();
    {
        const std::string out = ScrubText("Loaded D:\\Games\\Stonekeep\\data\\be.scn from C:\\Users\\ana.silva\\save.dat", facts);
        CHECK(out.find("ana.silva") == std::string::npos);
        CHECK(out.find("D:\\Games\\Stonekeep") == std::string::npos);
        CHECK(out.find("<install>") != std::string::npos && out.find("<home>") != std::string::npos);
        CHECK(out.find("be.scn") != std::string::npos);
    }
    {
        const std::string out = ScrubText("Opened C:\\Users\\OtherPerson\\AppData\\cfg.ini and /home/stranger/file.txt", PrivateFacts{});
        CHECK(out.find("OtherPerson") == std::string::npos && out.find("stranger") == std::string::npos);
    }
    {
        const std::string out = ScrubText("Mounted \\\\FILESERVER01\\PrivateShare\\stonekeep.iso", facts);
        CHECK(out.find("FILESERVER01") == std::string::npos && out.find("PrivateShare") == std::string::npos);
        CHECK(out.find("<network-path>") != std::string::npos);
    }
    {
        const std::string out = ScrubText("User ana.silva on DESKTOP-ANA7", facts);
        CHECK(out.find("ana.silva") == std::string::npos && out.find("DESKTOP-ANA7") == std::string::npos);
    }
    {
        const std::string out = ScrubText("Peer 192.168.1.42, IPv6 2001:0db8:85a3::8a2e:0370:7334, driver 31.0.15.3623", facts);
        CHECK(out.find("192.168.1.42") == std::string::npos && out.find("2001:0db8") == std::string::npos);
        CHECK(out.find("<ipv4>") != std::string::npos && out.find("<ipv6>") != std::string::npos);
        CHECK(out.find("31.0.15.3623") != std::string::npos);
    }
    const char* secrets[] = {"password=hunter2", "token: eyJhbGciOiJIUzI1NiJ9.payload.sig",
                             "api_key=sk_live_9876543210abcdef", "Authorization: Bearer my-secret-token",
                             "cookie=session_abc123def456", "friend_code=ABCD1234"};
    for (const char* line : secrets) {
        const std::string out = ScrubText(line, facts);
        CHECK(out.find("hunter2") == std::string::npos && out.find("eyJhbGciOiJIUzI1NiJ9") == std::string::npos &&
              out.find("sk_live_9876543210abcdef") == std::string::npos && out.find("my-secret-token") == std::string::npos &&
              out.find("session_abc123def456") == std::string::npos && out.find("ABCD1234") == std::string::npos);
        CHECK(out.find("<secret>") != std::string::npos);
    }
    {
        const std::string out = ScrubText("mail ana.silva@example.com about frame=1420 sha256=deadbeef 0x004A1B2C", facts);
        CHECK(out.find("ana.silva@example.com") == std::string::npos && out.find("<email>") != std::string::npos);
        CHECK(out.find("frame=1420") != std::string::npos && out.find("deadbeef") != std::string::npos &&
              out.find("0x004A1B2C") != std::string::npos);
    }
    {
        const std::string raw = std::string("a\r\nb\rc\td\x01\x02\x07\x1f" "e\xFF");
        const std::string out = ScrubText(raw, facts);
        CHECK(out.find('\r') == std::string::npos && out.find('\x01') == std::string::npos && out.find('\xFF') == std::string::npos);
        CHECK(out.find('\t') != std::string::npos);
    }
    CHECK(!GatherPrivateFacts({fs::path("D:/CustomInstall")}).install_folders.empty());
}

void TestLogsAndCrash() {
    TempFolder folder;
    const fs::path dir = folder.path();
    const auto now = fs::file_time_type::clock::now();
    Write(dir / "stonekeep_001.log", "launcher: starting the game\ngame: GOG.com English v1.2\n");
    Write(dir / "stonekeep_002.log", "launcher: starting the game\ngame: GOG.com English v1.2\nCRASH REPORT\n");
    Write(dir / "stonekeep_003.log", "launcher closed\n");
    Write(dir / "stonekeep_004.log", "launcher: starting the game\ngame: GOG.com English v1.2\nCRASH REPORT\n");
    Write(dir / "stonekeep_005.log", "launcher shown\n");
    Write(dir / "notes.txt", "not a log");
    std::error_code ec;
    fs::last_write_time(dir / "stonekeep_001.log", now - std::chrono::minutes(50), ec);
    fs::last_write_time(dir / "stonekeep_002.log", now - std::chrono::minutes(40), ec);
    fs::last_write_time(dir / "stonekeep_003.log", now - std::chrono::minutes(30), ec);
    fs::last_write_time(dir / "stonekeep_004.log", now - std::chrono::minutes(20), ec);
    fs::last_write_time(dir / "stonekeep_005.log", now - std::chrono::minutes(10), ec);

    const fs::path dmp = dir / "stonekeep_004.dmp";
    Write(dmp, Minidump(128));
    fs::last_write_time(dmp, now - std::chrono::minutes(20), ec);

    const auto logs = FindGameLogs(dir, dir / "stonekeep_005.log");
    CHECK(logs.size() == 4);
    CHECK(logs[0].name == "stonekeep_005.log" && logs[0].role == LogRole::kCurrentLauncher);
    CHECK(logs[1].name == "stonekeep_004.log" && logs[1].role == LogRole::kLastGameplay);
    CHECK(logs[1].Crashed() && logs[1].CanAttachCrash() && DefaultAttachCrashReport(logs[1]));
    CHECK(DefaultGameLog(logs) == 1);
    CHECK(ChooseGameLog(logs, dir / "stonekeep_002.log") == 2);
    CHECK(ChooseGameLog(logs, {}) == 1);
    CHECK(DumpNameOf("stonekeep_004.log") == "stonekeep_004.dmp");
    CHECK(DumpNameOf("other.log").empty());
    CHECK(CheckCrashDump(logs[1], dmp) == DumpProblem::kNone);
    CHECK(CheckCrashDump(logs[1], dir / "other.dmp") == DumpProblem::kNotThisLog);
    CHECK(CheckCrashDump(logs[1], dir / "sub" / "stonekeep_004.dmp") == DumpProblem::kNotThisLog);
    const fs::path empty = dir / "stonekeep_002.dmp";
    Write(empty, "");
    fs::last_write_time(empty, fs::last_write_time(dir / "stonekeep_002.log", ec), ec);
    CHECK(CheckCrashDump(logs[2], empty) == DumpProblem::kEmpty);
    Write(empty, std::string(64, 'X'));
    fs::last_write_time(empty, fs::last_write_time(dir / "stonekeep_002.log", ec), ec);
    CHECK(CheckCrashDump(logs[2], empty) == DumpProblem::kNotADump);

    const auto package = BuildIncidentPackage("The gate crashes", logs[1], Facts(), Private(), true);
    CHECK(package.has_value());
    CHECK(package->crash_dump.has_value());
    CHECK(package->Value("session") == "stonekeep_004");
    CHECK(package->Value("log_file") == "stonekeep_004.log");
    CHECK(package->Value("crash").find("CRASH REPORT") != std::string::npos);
}

// SK-RYHYQ5: the report held only the launcher's own session. The page must offer, and choose, the session in which the
// game was played, keep a session that could not write, and carry the storage lines even when the log is long.
void TestStorageLogSelection() {
    TempFolder folder;
    const fs::path dir = folder.path();
    const auto now = fs::file_time_type::clock::now();
    std::error_code ec;
    const std::string launcher_head =
        "2026-12-19 13:08:07 [info] session: stonekeep_006\n2026-12-19 13:08:07 [info] updater: No update available\n";
    Write(dir / "stonekeep_003.log", "launcher closed\n");
    Write(dir / "stonekeep_004.log",
          "2026-12-19 12:00:00 [info] launcher: starting the game\n2026-12-19 12:00:01 [info] game: Retail CD-ROM English (retail-en)\n");
    Write(dir / "stonekeep_005.log", "launcher closed\n");
    Write(dir / "stonekeep_006.log", launcher_head);
    fs::last_write_time(dir / "stonekeep_003.log", now - std::chrono::minutes(40), ec);
    fs::last_write_time(dir / "stonekeep_004.log", now - std::chrono::minutes(30), ec);
    fs::last_write_time(dir / "stonekeep_005.log", now - std::chrono::minutes(20), ec);
    fs::last_write_time(dir / "stonekeep_006.log", now - std::chrono::minutes(1), ec);

    auto logs = FindGameLogs(dir, dir / "stonekeep_006.log");
    CHECK(logs.size() == 2);
    CHECK(logs[0].name == "stonekeep_006.log" && logs[0].LauncherOnly() && !logs[0].storage_failure);
    CHECK(logs[1].name == "stonekeep_004.log" && !logs[1].LauncherOnly());
    CHECK(DefaultGameLog(logs) == 1);

    fs::remove(dir / "stonekeep_004.log");
    logs = FindGameLogs(dir, dir / "stonekeep_006.log");
    CHECK(logs.size() == 1 && logs[0].LauncherOnly());
    CHECK(DefaultGameLog(logs) == 0);

    Write(dir / "stonekeep_003.storage", "");
    logs = FindGameLogs(dir, dir / "stonekeep_006.log");
    CHECK(logs.size() == 2 && logs[1].name == "stonekeep_003.log" && logs[1].storage_failure);
    CHECK(StorageLogText(logs[1]) != nullptr && StorageLogText(logs[0]) == nullptr);
    CHECK(DefaultGameLog(logs) == 1);

    Write(dir / "stonekeep_004.log",
          "2026-12-19 12:00:00 [info] launcher: starting the game\n2026-12-19 12:00:01 [info] game: Retail CD-ROM English (retail-en)\n");
    fs::last_write_time(dir / "stonekeep_004.log", now - std::chrono::minutes(30), ec);
    logs = FindGameLogs(dir, dir / "stonekeep_006.log");
    CHECK(DefaultGameLog(logs) < logs.size() && logs[DefaultGameLog(logs)].storage_failure);
}

void TestStorageLinesReachTheReport() {
    TempFolder folder;
    const fs::path file = folder.path() / "stonekeep_007.log";
    std::string text =
        "2026-12-19 13:00:00 [info] storage: portable layout, root D:\\Games\\Stonekeep\n"
        "2026-12-19 13:00:00 [info] settings: 57 value(s) read from D:\\Games\\Stonekeep\\user\\stonekeep.ini\n"
        "2026-12-19 13:00:01 [info] game: Retail CD-ROM English\n";
    for (int i = 0; i < 20000; ++i) text += "2026-12-19 13:00:02 [info] audio: filler line number " + std::to_string(i) + "\n";
    text += "2026-12-19 14:00:00 [error] storage: settings were not saved: cannot replace D:\\Games\\Stonekeep\\user\\stonekeep.ini\n";
    Write(file, text);
    CHECK(fs::file_size(file) > kMostLogBytes * 4);

    const std::string lines = StorageLines(text);
    CHECK(lines.find("storage: portable layout") != std::string::npos);
    CHECK(lines.find("settings: 57 value(s)") != std::string::npos);
    CHECK(lines.find("settings were not saved") != std::string::npos);
    CHECK(lines.find("filler") == std::string::npos && lines.find("game: Retail") == std::string::npos);
    CHECK(StorageLines("nothing of the kind\n").empty());

    const auto package = BuildIncidentPackage("The settings are not kept", LogOf(file), Facts(), Private());
    CHECK(package.has_value());
    const std::string log_text = package->Value("log_text");
    CHECK(log_text.find("Storage and settings lines of this session") == 0);
    CHECK(log_text.find("storage: portable layout, root <install>") != std::string::npos);
    CHECK(log_text.find("settings: 57 value(s) read from <install>") != std::string::npos);
    CHECK(log_text.find("D:\\Games") == std::string::npos);
    CHECK(package->Value("log_clipped") == "yes");
    CHECK(log_text.size() <= kMostLogBytes);
}

// The privacy filter lengthens short network paths: an edition block clipped to its limit can outgrow the whole log text.
void TestScrubbedHeadStaysWithinTheLimit() {
    TempFolder folder;
    const fs::path file = folder.path() / "launcher_009.log";
    const std::string stamp = "2026-12-19 13:00:00 [info] ";
    const std::string sha(64, 'b');
    std::string line = "  source: \\\\a\\b";
    for (int i = 1; i < 12; ++i) line += ", \\\\a\\b";
    std::string block = stamp + "edition diagnostics begin: attempt 1\n" +
                        stamp + "  summary: candidate=1/1 state=Incompatible exe=SK.EXE exe_size=13 exe_sha256=" + sha + "\n";
    for (size_t bytes = 0; bytes < kMostEditionBytes + 4096; bytes += line.size() + 1) block += stamp + line + "\n";
    block += stamp + "edition diagnostics end: attempt 1\n";
    Write(file, block + stamp + "launcher closed\n");

    // each short path grows to <network-path>, so what the block's limit lets through outgrows the whole log text
    const sk::EditionAttempt attempt = ReadEditionAttempt(file);
    CHECK(attempt.attempt == 1 && attempt.block.size() > kMostEditionBytes);
    CHECK(ScrubText(line, Private()).find("\\\\a\\b") == std::string::npos);
    CHECK(ScrubText(line, Private()).size() * (kMostEditionBytes / (line.size() + 1)) > kMostLogBytes);

    const auto package = BuildIncidentPackage("An edition the launcher refuses", LogOf(file), Facts(), Private());
    CHECK(package.has_value());
    if (!package) return;
    const std::string log_text = package->Value("log_text");
    CHECK(log_text.size() <= kMostLogBytes);
    CHECK(log_text.find("Unknown edition diagnostics of attempt 1") == 0);
    CHECK(log_text.find("exe_sha256=" + sha) != std::string::npos && package->Value("exe_sha256") == sha);
    CHECK(log_text.find("<network-path>") != std::string::npos && log_text.find("\\\\a\\b") == std::string::npos);
    CHECK(package->Value("log_clipped") == "yes");
}

void TestShortEditionBlockIsNotClipped() {
    TempFolder folder;
    const fs::path file = folder.path() / "launcher_010.log";
    const std::string stamp = "2026-12-19 13:00:00 [info] ";
    const std::string sha(64, 'c');
    Write(file, stamp + "edition diagnostics begin: attempt 1\n" +
                    stamp + "  summary: candidate=1/1 state=Incompatible exe=SK.EXE exe_size=13 exe_sha256=" + sha + "\n" +
                    stamp + "  source: \\\\a\\b\n" + stamp + "edition diagnostics end: attempt 1\n" + stamp + "launcher closed\n");
    const auto package = BuildIncidentPackage("An edition the launcher refuses", LogOf(file), Facts(), Private());
    CHECK(package.has_value());
    if (!package) return;
    const std::string log_text = package->Value("log_text");
    CHECK(log_text.find("Unknown edition diagnostics of attempt 1") == 0 && log_text.find("exe_sha256=" + sha) != std::string::npos);
    CHECK(log_text.find("<network-path>") != std::string::npos && log_text.find("launcher closed") != std::string::npos);
    CHECK(package->Value("log_clipped") == "no");
}

void TestPackageAndRequest() {
    TempFolder folder;
    const fs::path log = folder.path() / "stonekeep_007.log";
    std::string text = "launcher: starting the game\ngame: GOG.com English v1.2\n";
    for (int i = 0; i < 12000; i++) text += "line " + std::to_string(i) + " with C:\\Users\\ana.silva\\save.dat and 10.20.30.40\n";
    Write(log, text);
    const GameLog game = LogOf(log);
    const auto package = BuildIncidentPackage("  The gate crashes  ", game, Facts(), Private(), false);
    CHECK(package.has_value());
    CHECK(package->Value("description") == "The gate crashes");
    CHECK(package->Value("project") == "Stonekeep Recompiled");
    CHECK(package->Value("session") == "stonekeep_007");
    CHECK(package->Value("log_clipped") == "yes");
    CHECK(package->Value("log_text").size() <= kMostLogBytes);
    CHECK(package->Value("log_text").find("ana.silva") == std::string::npos);
    CHECK(package->Value("log_text").find("10.20.30.40") == std::string::npos);
    CHECK(IncidentPreviewText(*package).find("Description") != std::string::npos);
    const std::string request = IncidentRequestJson(*package, std::string(32, 'c'));
    const auto parsed = json::Parse(request);
    CHECK(parsed && parsed->IsObject());
    CHECK(parsed->StringOr("project") == "Stonekeep Recompiled");
    CHECK(parsed->StringOr("client_id").size() == 32);
    CHECK(CheckDraft("  short  ", true) == DraftProblem::kDescriptionTooShort);
    CHECK(CheckDraft("1234567890", false) == DraftProblem::kNoLog);
    CHECK(CheckDraft("1234567890", true) == DraftProblem::kNone);
}

void TestClientAgainstStandIn() {
    TempFolder folder;
    const fs::path log = folder.path() / "stonekeep_008.log";
    Write(log, "launcher: starting the game\ngame: GOG.com English v1.2\nCRASH REPORT\n");
    GameLog game = LogOf(log);
    const fs::path dmp = folder.path() / "stonekeep_008.dmp";
    Write(dmp, Minidump(128));
    game.crash = CrashDump{dmp, "stonekeep_008.dmp", 128};
    game.crash_problem = DumpProblem::kNone;
    game.written = std::time(nullptr);
    const auto package = BuildIncidentPackage("A crash while opening the gate", game, Facts(), Private(), true);
    CHECK(package.has_value());

    std::vector<std::string> urls;
    std::string filed_body;
    int chunks = 0;
    ServiceConfig config;
    config.endpoint = ResolveEndpoint("https://reports.example", "");
    config.post = [&](const std::string& url, const std::string& body, const HttpLimits&) {
        urls.push_back(url);
        HttpReply reply;
        reply.status = 200;
        if (url == "https://reports.example/v1/reports") {
            filed_body = body;
            reply.status = 201;
            reply.body = "{\"ticket\":\"SK-ABC234\",\"receipt\":\"" + std::string(64, 'b') +
                         "\",\"submitted_at\":123,\"dump\":\"expected\",\"dump_chunk_bytes\":65536}";
        } else if (url == "https://reports.example/v1/reports/dump/start") {
            reply.body = "{\"stored\":0,\"bytes\":128,\"complete\":false}";
        } else if (url == "https://reports.example/v1/reports/dump/end") {
            reply.body = "{\"stored\":128,\"bytes\":128,\"complete\":true}";
        } else if (url == "https://reports.example/v1/reports/status") {
            reply.body = "{\"reports\":[{\"ticket\":\"SK-ABC234\",\"status\":\"fixed\",\"status_updated_at\":5,\"fixed_version\":\"0.2.0\"}]}";
        } else if (url == "https://reports.example/v1/reports/read") {
            reply.body = "{\"report\":{\"description\":\"A crash\",\"project\":\"Stonekeep Recompiled\"}}";
        } else if (url == "https://reports.example/v1/reports/feedback") {
            reply.body = "{\"ticket\":\"SK-ABC234\",\"revision\":5,\"test_feedback\":\"not_fixed\"}";
        }
        return reply;
    };
    config.post_binary = [&](const std::string&, const uint8_t* data, size_t size, const std::vector<HttpHeader>& headers, const HttpLimits&) {
        ++chunks;
        CHECK(size > 4 && data[0] == 'D' && data[1] == 'I');
        CHECK(std::any_of(headers.begin(), headers.end(), [](const HttpHeader& h) { return h.first == "X-SK-Dump-Offset"; }));
        HttpReply reply;
        reply.status = 200;
        reply.body = "{\"stored\":128,\"bytes\":128}";
        return reply;
    };
    const IncidentReceipt receipt = FileIncident(config, folder.path() / "user", *package);
    CHECK(receipt.outcome == IncidentOutcome::kSent);
    CHECK(receipt.ticket == "SK-ABC234");
    CHECK(receipt.credential == std::string(64, 'b'));
    CHECK(receipt.crash == CrashUpload::kUploaded);
    CHECK(chunks == 1);
    CHECK(filed_body.find("stonekeep_008.dmp") != std::string::npos);
    CHECK(filed_body.find("10.20.30.40") == std::string::npos);

    const auto statuses = FetchReportStatuses(config, {TrackedReportOf(*package, receipt)});
    CHECK(statuses && statuses->size() == 1 && statuses->front().status == "fixed" && statuses->front().fixed_version == "0.2.0");
    const auto stored = FetchSentReport(config, TrackedReportOf(*package, receipt));
    CHECK(stored && stored->Value("description") == "A crash");
    const FeedbackAnswer answer = SendTestFeedback(config, TrackedReportOf(*package, receipt), "not_fixed", Facts());
    CHECK(answer.outcome == FeedbackOutcome::kSaved);
    CHECK(!urls.empty());
}

void TestOutcomes() {
    CHECK(IncidentOutcomeOf(201, "", HttpFailure::kNone) == IncidentOutcome::kSent);
    CHECK(IncidentOutcomeOf(429, "report_hourly_limit", HttpFailure::kNone) == IncidentOutcome::kRecentLimit);
    CHECK(IncidentOutcomeOf(429, "report_daily_limit", HttpFailure::kNone) == IncidentOutcome::kDailyLimit);
    CHECK(IncidentOutcomeOf(400, "bad_request", HttpFailure::kNone) == IncidentOutcome::kRefused);
    CHECK(IncidentOutcomeOf(0, "", HttpFailure::kTimedOut) == IncidentOutcome::kUnreachable);
    CHECK(IncidentOutcomeOf(502, "unavailable", HttpFailure::kNone) == IncidentOutcome::kServiceError);
    CHECK(std::string(IncidentLimitTitle(IncidentOutcome::kDailyLimit)) == "Daily report limit reached");
}

void TestHistory() {
    TempFolder folder;
    const fs::path file = folder.path() / "bug_reports.json";
    ReportHistory history(file);
    TrackedReport first;
    first.ticket = "SK-ABC234";
    first.receipt = std::string(64, 'b');
    first.submitted_at = 100;
    first.description = "A crash";
    first.log_file = "stonekeep_008.log";
    first.status = "new";
    CHECK(history.Add(first));
    CHECK(history.reports().size() == 1);

    ReportHistory reloaded(file);
    reloaded.Load();
    CHECK(reloaded.reports().size() == 1 && reloaded.reports().front().ticket == "SK-ABC234");
    ReportStatus status;
    status.ticket = "SK-ABC234";
    status.status = "awaiting_player_test";
    status.updated_at = 200;
    status.player_message = "Please try the new build";
    CHECK(reloaded.Apply({status}, {"SK-ABC234"}));
    CHECK(reloaded.HasUnseen() && reloaded.HasUnseenMessage());
    CHECK(reloaded.NextUnseen() == "SK-ABC234");
    CHECK(reloaded.MarkSeen("SK-ABC234"));
    CHECK(reloaded.RecordTestFeedback("SK-ABC234", 200, "not_fixed"));
    CHECK(PlayerTestOf(reloaded.reports().front()) == PlayerTest::kStillHappening);
    CHECK(reloaded.Remove("SK-ABC234"));
    CHECK(reloaded.reports().empty());
}

void TestTranslations() {
    const char* keys[] = {
        "Bug Report", "Report a problem and send it with one game log.", "1. Report the problem", "2. Choose one game log",
        "3. Preview what will be sent", "4. Send", "Description", "Please describe the problem, minimum 10 characters",
        "Selected log", "Size", "Last written", "View selected log", "Crash detected", "Attach crash report",
        "Open preview", "Close preview", "Send report", "Report sent successfully", "Copy report ID",
        "Report ID copied.", "Cannot reach the online service", "The report was not accepted",
        "The online service could not take the report", "Too many reports were sent recently",
        "Daily report limit reached", "My reports", "No reports sent from this PC",
        "Show", "Send a new report", "Loading Bug Report...",
    };
    // English is the key itself, and the runtime never loads an English table, so the pack is checked directly.
    InterfaceText english;
    std::string error;
    CHECK(LoadEmbeddedInterface("en", &english, &error));
    for (const char* key : keys) {
        const bool listed = std::any_of(english.rows.begin(), english.rows.end(),
                                        [key](const InterfaceRow& row) { return row.english == key && row.text == key; });
        if (!listed) std::fprintf(stderr, "missing en interface text: %s\n", key);
        CHECK(listed);
    }
    InterfaceText portuguese;
    CHECK(LoadEmbeddedInterface("pt-BR", &portuguese, &error));
    for (const char* key : keys) {
        const bool listed = std::any_of(portuguese.rows.begin(), portuguese.rows.end(),
                                        [key](const InterfaceRow& row) { return row.english == key && !row.text.empty(); });
        if (!listed) std::fprintf(stderr, "missing pt-BR translation: %s\n", key);
        CHECK(listed);
    }
    CHECK(!sk::HasEmbeddedInterface("fr") && !sk::HasEmbeddedInterface("de"));
}

void TestNothingIsSentOnItsOwn() {
    const std::string page = Read(std::string(STONEKEEP_SOURCE_DIR) + "/src/launcher/bug_report_page.cpp");
    CHECK(page.find("std::thread([delivery") != std::string::npos);
    CHECK(page.find("FileIncident(config") != std::string::npos);
    CHECK(page.find("Send report") != std::string::npos);
    const std::string client = Read(std::string(STONEKEEP_SOURCE_DIR) + "/src/launcher/bug_report_client.cpp");
    CHECK(client.find("WinHttpOpen") == std::string::npos);
    CHECK(client.find("PostJsonOverHttps") == std::string::npos);
}

}  // namespace

int main() {
    TestJson();
    TestEndpointAndHttp();
    TestPrivacy();
    TestLogsAndCrash();
    TestStorageLogSelection();
    TestStorageLinesReachTheReport();
    TestScrubbedHeadStaysWithinTheLimit();
    TestShortEditionBlockIsNotClipped();
    TestPackageAndRequest();
    TestClientAgainstStandIn();
    TestOutcomes();
    TestHistory();
    TestTranslations();
    TestNothingIsSentOnItsOwn();
    if (g_failures) {
        std::fprintf(stderr, "%d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("%d checks passed\n", g_checks);
    return 0;
}
