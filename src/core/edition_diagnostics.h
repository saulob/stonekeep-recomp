// What a Stonekeep selection the port cannot import looks like, written for the log: every executable and catalog file
// with its size and SHA-256, what differs from the closest known editions and why the import was refused. Strictly
// read-only: nothing is executed, copied or sent, and a result never makes an edition supported.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "core/discovery.h"

namespace sk {

inline constexpr char kEditionDiagnosticsBegin[] = "edition diagnostics begin";
inline constexpr char kEditionDiagnosticsEnd[] = "edition diagnostics end";
// One line per candidate inside the block: "summary: candidate=1/2 state=Incompatible exe=... exe_sha256=<64 hex> ...".
inline constexpr char kEditionSummary[] = "summary:";

inline constexpr unsigned long long kDiagnosticHashLimit = 1ull << 30;
inline constexpr size_t kDiagnosticMaxExecutables = 12;
inline constexpr size_t kDiagnosticMaxListed = 40;
inline constexpr size_t kDiagnosticExecutableLimit = 8u << 20;

// A candidate that cannot be imported and is worth describing: not ready and not a demo.
bool NeedsDiagnostics(CandidateState state);

// Fills Candidate::diagnostics of every candidate that needs it, reading each file once (the hashes already computed while
// validating are reused). Honors options.cancel and reports bytes through options.progress; `result->cancelled` is set when
// stopped, and the candidates then keep no diagnostics.
void DiagnoseUnimportable(DiscoveryResult* result, const DiscoveryOptions& options);

// The block for the log: begin line, one section per candidate that has diagnostics, end line. Empty when none has.
std::vector<std::string> EditionDiagnosticsBlock(const DiscoveryResult& result, int attempt, const std::string& port_version);

// The value of `key=` in a "summary:" line, up to the next space; empty when absent.
std::string SummaryValue(std::string_view line, std::string_view key);

} // namespace sk
