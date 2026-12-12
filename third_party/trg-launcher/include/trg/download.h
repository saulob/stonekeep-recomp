// HTTPS downloads for launcher pages (shader packs, updates, ...). Windows uses
// WinHTTP; Linux and macOS use the system's curl. Nothing is contacted unless
// the game calls these, so a launcher stays offline until the player asks.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace trg {

class Task;

struct HttpHeader {
  std::string name;
  std::string value;
};

// What a request did, for diagnostics and for deciding whether to try again.
struct HttpReport {
  int status = 0;                // last HTTP status received, 0 when none arrived
  unsigned long system_error = 0;
  long long bytes = 0;           // body bytes received
  long long expected = -1;       // Content-Length of the final response, -1 when unknown
  int redirects = 0;
  std::string host;              // host of the last request
  bool timed_out = false;
  bool cancelled = false;
  bool interrupted = false;      // the connection dropped or the body ended early
  bool transient = false;        // worth trying again later
  // Empty on success, else cancelled, timeout, network, http, interrupted, invalid, too_large, policy, file,
  // integrity or busy.
  std::string reason;
  int attempts = 0;
  long long retry_after_ms = -1;  // the last response's Retry-After in seconds, -1 when absent or a date
};

// Every limit is finite: zero or negative values are refused before anything is requested. The defaults are the
// largest a release package needs; smaller requests (release metadata, checksums) should set their own.
struct HttpOptions {
  std::vector<HttpHeader> headers;  // sent to the first host only, never to a redirect target
  std::string user_agent = "TRG-Launcher/1.1";
  // DNS, connect, TLS and sending the request.
  int connect_timeout_ms = 15000;
  // Waiting for the response headers, and the longest gap between body bytes.
  int receive_timeout_ms = 30000;
  // The whole operation: every attempt, redirect and wait between attempts.
  int total_timeout_ms = 30 * 60 * 1000;
  long long max_bytes = 1ll << 30;
  // 0 uses the size the server reports; otherwise this is the expected total.
  long long progress_total = 0;
  int max_redirects = 5;
  // Repeats after 408, 429, 500, 502, 503, 504, timeouts and dropped connections only; at most 5. The wait doubles
  // from retry_delay_ms up to max_retry_delay_ms, or follows Retry-After; a longer Retry-After ends the retries.
  int max_retries = 2;
  int retry_delay_ms = 1000;
  int max_retry_delay_ms = 10000;
  // Names the request in the log ("release metadata", "checksum", "update package").
  std::string operation;
  // When set, the first address and every redirect target must pass before it is requested.
  std::function<bool(const std::string& url)> allow_url;
  HttpReport* report = nullptr;
  std::function<void(const std::string&)> log;
  // DownloadFile only: checks the complete temporary file before it replaces the destination. A non-empty result is
  // the error, and the destination stays as it was.
  std::function<std::string(const std::string& utf8_temporary_path)> verify;
};

// The redirect policy HttpGet and DownloadFile apply: "" and the absolute address
// in `next` when a redirect from `from` to `location` may be followed, else why not.
std::string RedirectTarget(const std::string& from, const std::string& location, std::string& next);

// Same scheme, host and port. The caller's headers go to the first address's origin only.
bool SameOrigin(const std::string& a, const std::string& b);

// GETs `url` (following redirects) into `out`. When `task` is given it reports
// progress and stops on Cancel. Returns "" on success, else an error message.
std::string HttpGet(const std::string& url, std::string& out, Task* task = nullptr,
                    const HttpOptions& options = {});

// POSTs `body` as `content_type` to `url` and reads a 200 answer into `out`, with the same limits, timeouts,
// cancellation and logging as HttpGet. A redirect is refused, never followed: a request that may change something
// on the server is not sent again elsewhere. It is repeated only when options.max_retries asks for it, which a
// caller sets only for a request that is safe to repeat. With curl (Linux) the body reaches curl through an
// in-memory file, never a file on disk or the command line. Not available with curl on macOS.
std::string HttpPost(const std::string& url, const std::string& body, const std::string& content_type,
                     std::string& out, Task* task = nullptr, const HttpOptions& options = {});

// Downloads `url` to `utf8_path` on a Task, through a `<path>.<pid>-<n>.part` file
// of its own in the same folder. Anything short of a complete, verified file
// removes only that file and leaves `<path>` as it was. A link at `<path>` is refused,
// and so is a second download of `<path>` while one is running, in any process.
std::string DownloadFile(Task& task, const std::string& url, const std::string& utf8_path,
                         const HttpOptions& options = {});

}  // namespace trg
