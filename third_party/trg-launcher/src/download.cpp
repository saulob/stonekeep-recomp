#include "trg/download.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <limits>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "trg/platform.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#include <winhttp.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/file.h>
#if defined(__linux__)
#include <sys/mman.h>
#endif
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

namespace trg {
namespace {

using Clock = std::chrono::steady_clock;
using Sink = std::function<bool(const char*, size_t)>;

struct PostBody {
  const std::string* data = nullptr;
  std::string content_type;
};

constexpr const char* kTooSlow = "The server took too long to answer.";
constexpr const char* kInterrupted = "The download was interrupted.";
constexpr const char* kUnreachable = "Could not reach the server. Check your internet connection and try again.";
constexpr const char* kTooMuch = "The server sent more data than expected.";
constexpr const char* kTooManyRedirects = "The server redirected too many times.";
constexpr const char* kInsecureRedirect = "The server redirected to an insecure address.";
constexpr const char* kBadAddress = "Not a valid web address.";
constexpr const char* kNotAllowed = "The download address is not allowed.";
constexpr const char* kNotSaved = "The download could not be saved.";
constexpr const char* kRedirectLoop = "The server redirected in a loop.";
constexpr const char* kUnsupportedRedirect = "The server redirected to an unsupported address.";
constexpr const char* kInvalidResponse = "The server sent an invalid response.";

constexpr const char* kBadLimits = "The download limits are not valid.";
constexpr const char* kBusy = "Another download is already writing this file.";
constexpr int kMaxRetries = 5;

std::atomic<unsigned> g_part_sequence{0};

// Delay-seconds only; an HTTP date or anything else gives -1, and the usual backoff applies.
long long RetryAfterMs(const std::string& value) {
  if (value.empty() || value.size() > 9 || value.find_first_not_of("0123456789") != std::string::npos) {
    return -1;
  }
  return std::stoll(value) * 1000;
}

// Every value, in every Content-Length field, must be the same plain decimal number (RFC 9110 allows repeats).
bool ParseContentLength(const std::vector<std::string>& fields, long long& length) {
  length = -1;
  for (const std::string& field : fields) {
    for (size_t at = 0;;) {
      const size_t comma = field.find(',', at);
      std::string_view item = std::string_view(field).substr(at, comma == std::string::npos ? std::string::npos
                                                                                               : comma - at);
      while (!item.empty() && (item.front() == ' ' || item.front() == '\t')) {
        item.remove_prefix(1);
      }
      while (!item.empty() && (item.back() == ' ' || item.back() == '\t')) {
        item.remove_suffix(1);
      }
      if (item.empty()) {
        return false;
      }
      long long value = 0;
      for (const char c : item) {
        if (c < '0' || c > '9' || value > (std::numeric_limits<long long>::max() - (c - '0')) / 10) {
          return false;
        }
        value = value * 10 + (c - '0');
      }
      if (length >= 0 && value != length) {
        return false;
      }
      length = value;
      if (comma == std::string::npos) {
        break;
      }
      at = comma + 1;
    }
  }
  return true;
}

bool ValidHeader(const HttpHeader& header) {
  if (header.name.empty()) {
    return false;
  }
  for (const char c : header.name) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') {
      return false;
    }
  }
  for (const char c : header.value) {
    if (c == '\r' || c == '\n' || c == '\0') {
      return false;
    }
  }
  return true;
}

bool ValidLimits(const HttpOptions& options) {
  return options.connect_timeout_ms > 0 && options.receive_timeout_ms > 0 && options.total_timeout_ms > 0 &&
         options.max_bytes > 0 && options.max_redirects >= 0 && options.max_retries >= 0 &&
         options.max_retries <= kMaxRetries && options.retry_delay_ms >= 0 && options.max_retry_delay_ms >= 0;
}

bool ValidOptions(const HttpOptions& options) {
  if (options.user_agent.find_first_of("\r\n") != std::string::npos) {
    return false;
  }
  for (const HttpHeader& header : options.headers) {
    if (!ValidHeader(header)) {
      return false;
    }
  }
  return true;
}

struct ParsedUrl {
  std::string scheme;
  std::string host;
  int port = 0;
  std::string target;  // path and query

  bool Secure() const { return scheme == "https"; }
  bool SameOrigin(const ParsedUrl& other) const {
    return scheme == other.scheme && host == other.host && port == other.port;
  }
  std::string Origin() const {
    const bool default_port = port == (Secure() ? 443 : 80);
    const std::string authority = host.find(':') == std::string::npos ? host : "[" + host + "]";
    return scheme + "://" + authority + (default_port ? std::string() : ":" + std::to_string(port));
  }
};

std::string Lower(std::string text) {
  for (char& c : text) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return text;
}

bool ParseUrl(const std::string& url, ParsedUrl& out) {
  for (const char c : url) {
    if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f || c == '\\') {
      return false;
    }
  }
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) {
    return false;
  }
  out.scheme = Lower(url.substr(0, scheme_end));
  if (out.scheme != "https" && out.scheme != "http") {
    return false;
  }
  std::string rest = url.substr(scheme_end + 3);
  if (const size_t fragment = rest.find('#'); fragment != std::string::npos) {
    rest.resize(fragment);
  }
  const size_t authority_end = rest.find_first_of("/?");
  const std::string authority = rest.substr(0, authority_end);
  out.target = authority_end == std::string::npos ? "/" : rest.substr(authority_end);
  if (out.target[0] == '?') {
    out.target.insert(out.target.begin(), '/');
  }
  if (authority.empty() || authority.find('@') != std::string::npos) {
    return false;
  }
  std::string port_text;
  if (authority[0] == '[') {
    const size_t close = authority.find(']');
    if (close == std::string::npos) {
      return false;
    }
    out.host = authority.substr(1, close - 1);
    if (close + 1 < authority.size()) {
      if (authority[close + 1] != ':') {
        return false;
      }
      port_text = authority.substr(close + 2);
    }
  } else {
    const size_t colon = authority.rfind(':');
    out.host = authority.substr(0, colon);
    if (colon != std::string::npos) {
      port_text = authority.substr(colon + 1);
    }
  }
  if (out.host.empty()) {
    return false;
  }
  for (const char c : out.host) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_' && c != ':') {
      return false;
    }
  }
  out.host = Lower(out.host);
  out.port = out.Secure() ? 443 : 80;
  if (!port_text.empty()) {
    char* end = nullptr;
    const long port = std::strtol(port_text.c_str(), &end, 10);
    if (*end != '\0' || port <= 0 || port > 65535) {
      return false;
    }
    out.port = static_cast<int>(port);
  }
  return true;
}

std::string ResolveLocation(const ParsedUrl& base, const std::string& location) {
  if (location.rfind("https://", 0) == 0 || location.rfind("http://", 0) == 0) {
    return location;
  }
  if (location.rfind("//", 0) == 0) {
    return base.scheme + ":" + location;
  }
  if (!location.empty() && location[0] == '/') {
    return base.Origin() + location;
  }
  std::string directory = base.target.substr(0, base.target.find('?'));
  directory.resize(directory.rfind('/') + 1);
  return base.Origin() + directory + location;
}

// The scheme of an absolute reference (RFC 3986 section 3.1), or empty for a relative one.
std::string SchemeOf(const std::string& reference) {
  const size_t colon = reference.find(':');
  if (colon == std::string::npos || colon == 0 || !std::isalpha(static_cast<unsigned char>(reference[0]))) {
    return {};
  }
  for (size_t i = 1; i < colon; ++i) {
    const char c = reference[i];
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '+' && c != '-' && c != '.') {
      return {};
    }
  }
  return Lower(reference.substr(0, colon));
}

const char* RedirectError(const ParsedUrl& current, const std::string& location, ParsedUrl& next) {
  const std::string scheme = SchemeOf(location);
  if (!scheme.empty() && scheme != "http" && scheme != "https") {
    return kUnsupportedRedirect;
  }
  if (!ParseUrl(scheme.empty() ? ResolveLocation(current, location) : location, next)) {
    return kBadAddress;
  }
  if (current.Secure() && !next.Secure()) {
    return kInsecureRedirect;
  }
  return nullptr;
}

bool IsRedirectStatus(int status) {
  return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

bool IsTransientStatus(int status) {
  return status == 408 || status == 429 || status == 500 || status == 502 || status == 503 || status == 504;
}

long long ElapsedMs(Clock::time_point since) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - since).count();
}

std::string OperationName(const HttpOptions& options) {
  return options.operation.empty() ? std::string("request") : options.operation;
}

void LogResult(const HttpOptions& options, const HttpReport& report, const char* outcome, Clock::time_point started) {
  if (!options.log) {
    return;
  }
  options.log("http " + OperationName(options) + ": " + outcome + " host=" + report.host +
              " status=" + std::to_string(report.status) + " error=" + std::to_string(report.system_error) +
              " bytes=" + std::to_string(report.bytes) + "/" + std::to_string(report.expected) +
              " redirects=" + std::to_string(report.redirects) + " elapsed_ms=" + std::to_string(ElapsedMs(started)) +
              (report.reason.empty() ? std::string() : " reason=" + report.reason));
}

const char* FailureReason(const HttpReport& report, const std::string& error) {
  if (report.cancelled) {
    return "cancelled";
  }
  if (report.timed_out) {
    return "timeout";
  }
  if (error == kTooMuch) {
    return "too_large";
  }
  if (error == kNotSaved) {
    return "file";
  }
  if (error == kInvalidResponse) {
    return "invalid";
  }
  if (error == kTooManyRedirects || error == kRedirectLoop || error == kInsecureRedirect || error == kNotAllowed ||
      error == kBadAddress || error == kUnsupportedRedirect) {
    return "policy";
  }
  if (report.interrupted) {
    return "interrupted";
  }
  return report.status != 0 && report.status != 200 ? "http" : "network";
}

std::string StatusError(HttpReport& report) {
  report.transient = IsTransientStatus(report.status);
  return "The server answered " + std::to_string(report.status) + ".";
}

Clock::time_point TotalDeadline(const HttpOptions& options, Clock::time_point started) {
  return options.total_timeout_ms > 0 ? started + std::chrono::milliseconds(options.total_timeout_ms)
                                      : Clock::time_point::max();
}

long long ProgressTotal(const HttpOptions& options, const HttpReport& report) {
  return options.progress_total > 0 ? options.progress_total : report.expected;
}

enum class Hop { kDone, kRedirect, kFailed };

using HopFetch = std::function<Hop(const ParsedUrl& target, bool same_origin, std::string& error,
                                   std::string& location)>;

// Redirects are followed here, not by the backend, so each one is counted, logged and checked: only https may
// stay https, and the caller's headers go to the first origin only.
std::string FollowRedirects(const ParsedUrl& first, const HttpOptions& options, HttpReport& report,
                            Clock::time_point started, const HopFetch& fetch) {
  ParsedUrl current = first;
  std::vector<std::string> visited;
  std::string error;
  for (;;) {
    visited.push_back(current.Origin() + current.target);
    if (options.allow_url && !options.allow_url(visited.back())) {
      error = kNotAllowed;
      break;
    }
    std::string location;
    const Hop hop = fetch(current, current.SameOrigin(first), error, location);
    if (hop == Hop::kDone) {
      error.clear();
      break;
    }
    if (hop == Hop::kFailed) {
      break;
    }
    if (report.redirects >= options.max_redirects) {
      error = kTooManyRedirects;
      break;
    }
    ParsedUrl next;
    if (const char* refused = RedirectError(current, location, next)) {
      error = refused;
      break;
    }
    if (std::find(visited.begin(), visited.end(), next.Origin() + next.target) != visited.end()) {
      error = kRedirectLoop;
      break;
    }
    ++report.redirects;
    LogResult(options, report, "redirect", started);
    current = std::move(next);
  }
  report.reason = error.empty() ? std::string() : FailureReason(report, error);
  LogResult(options, report, error.empty() ? "done" : "failed", started);
  return error;
}

}  // namespace

#if defined(_WIN32)

namespace {

std::wstring Widen(const std::string& text) {
  if (text.empty()) {
    return {};
  }
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
  if (length <= 0) {
    return {};
  }
  std::wstring wide(size_t(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), wide.data(), length);
  return wide;
}

std::string Narrow(const std::wstring& text) {
  if (text.empty()) {
    return {};
  }
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
  if (length <= 0) {
    return {};
  }
  std::string narrow(size_t(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), narrow.data(), length, nullptr, nullptr);
  return narrow;
}

std::wstring QueryHeader(HINTERNET request, DWORD level) {
  DWORD size = 0;
  WinHttpQueryHeaders(request, level, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size,
                      WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
    return {};
  }
  std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
  if (!WinHttpQueryHeaders(request, level, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size,
                           WINHTTP_NO_HEADER_INDEX)) {
    return {};
  }
  value.resize(size / sizeof(wchar_t));
  return value;
}

// WinHTTP's own timeouts do not cover proxy discovery, redirects or a peer that stops mid-response, and a
// synchronous call cannot be interrupted from its own thread. This closes the request handle from outside
// when a stage runs out of time or the task is cancelled, which makes the blocked call return.
class Watchdog {
 public:
  enum class Reason { kNone, kStalled, kTotal, kCancelled };

  Watchdog(Task* task, Clock::time_point total_deadline) : task_(task), total_deadline_(total_deadline) {
    thread_ = std::thread([this] { Run(); });
  }
  ~Watchdog() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
  }
  Watchdog(const Watchdog&) = delete;
  Watchdog& operator=(const Watchdog&) = delete;

  void Arm(HINTERNET handle, int budget_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    handle_ = handle;
    stage_deadline_ = Clock::now() + std::chrono::milliseconds(budget_ms);
  }
  void Touch(int budget_ms) {
    std::lock_guard<std::mutex> lock(mutex_);
    stage_deadline_ = Clock::now() + std::chrono::milliseconds(budget_ms);
  }
  // True when the caller still owns the handle and must close it.
  bool Release() {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool owned = handle_ != nullptr;
    handle_ = nullptr;
    return owned;
  }
  Reason reason() const { return reason_.load(); }

 private:
  void Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_) {
      wake_.wait_for(lock, std::chrono::milliseconds(50));
      if (stop_ || !handle_ || reason_.load() != Reason::kNone) {
        continue;
      }
      const auto now = Clock::now();
      Reason fire = Reason::kNone;
      if (task_ && task_->cancelled()) {
        fire = Reason::kCancelled;
      } else if (now >= total_deadline_) {
        fire = Reason::kTotal;
      } else if (now >= stage_deadline_) {
        fire = Reason::kStalled;
      }
      if (fire != Reason::kNone) {
        reason_ = fire;
        HINTERNET handle = handle_;
        handle_ = nullptr;
        WinHttpCloseHandle(handle);
      }
    }
  }

  Task* task_;
  Clock::time_point total_deadline_;
  Clock::time_point stage_deadline_ = Clock::time_point::max();
  HINTERNET handle_ = nullptr;
  std::atomic<Reason> reason_{Reason::kNone};
  bool stop_ = false;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::thread thread_;
};

// Each Content-Length field the response carries; a length beside a transfer coding is ambiguous framing.
bool ResponseLength(HINTERNET request, long long& expected) {
  std::vector<std::string> fields;
  for (DWORD index = 0;;) {
    DWORD size = 0;
    DWORD at = index;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER,
                        &size, &at);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
      break;
    }
    std::wstring value(size / sizeof(wchar_t) + 1, L'\0');
    at = index;
    if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size,
                             &at)) {
      return false;
    }
    value.resize(size / sizeof(wchar_t));
    fields.push_back(Narrow(value));
    if (at <= index) {
      break;
    }
    index = at;
  }
  if (!fields.empty() && !QueryHeader(request, WINHTTP_QUERY_TRANSFER_ENCODING).empty()) {
    return false;
  }
  return ParseContentLength(fields, expected);
}

bool IsSecurityError(DWORD error) {
  return error == ERROR_WINHTTP_SECURE_FAILURE || error == ERROR_WINHTTP_SECURE_CERT_DATE_INVALID ||
         error == ERROR_WINHTTP_SECURE_CERT_CN_INVALID || error == ERROR_WINHTTP_SECURE_INVALID_CA ||
         error == ERROR_WINHTTP_SECURE_CERT_REV_FAILED || error == ERROR_WINHTTP_SECURE_CHANNEL_ERROR ||
         error == ERROR_WINHTTP_SECURE_INVALID_CERT || error == ERROR_WINHTTP_SECURE_CERT_REVOKED ||
         error == ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE;
}

std::string FailureFor(DWORD error, Watchdog::Reason reason, bool receiving, HttpReport& report) {
  report.system_error = error;
  if (reason == Watchdog::Reason::kCancelled) {
    report.cancelled = true;
    return "Cancelled.";
  }
  if (reason != Watchdog::Reason::kNone || error == ERROR_WINHTTP_TIMEOUT) {
    report.timed_out = true;
    report.transient = true;
    return kTooSlow;
  }
  if (receiving) {
    report.interrupted = true;
    report.transient = true;
    return kInterrupted;
  }
  // WinHTTP reports a connection closed before any answer the same way as malformed headers.
  if (error == ERROR_WINHTTP_INVALID_SERVER_RESPONSE) {
    report.transient = true;
    return kInvalidResponse;
  }
  report.transient = !IsSecurityError(error);
  return kUnreachable;
}

struct Handles {
  Watchdog& dog;
  HINTERNET connection = nullptr;
  HINTERNET request = nullptr;
  ~Handles() {
    if (request && dog.Release()) {
      WinHttpCloseHandle(request);
    }
    if (connection) {
      WinHttpCloseHandle(connection);
    }
  }
};

Hop FetchHop(HINTERNET session, Watchdog& dog, const ParsedUrl& target, bool send_headers, const HttpOptions& options,
             const PostBody* post, const Sink& sink, Task* task, HttpReport& report, std::string& error,
             std::string& location) {
  report.host = target.host;
  report.status = 0;
  report.expected = -1;
  report.system_error = 0;

  Handles handles{dog};
  const std::wstring host = Widen(target.host);
  const std::wstring path = Widen(target.target);
  handles.connection = WinHttpConnect(session, host.c_str(), INTERNET_PORT(target.port), 0);
  if (!handles.connection) {
    error = FailureFor(GetLastError(), dog.reason(), false, report);
    return Hop::kFailed;
  }
  handles.request = WinHttpOpenRequest(handles.connection, post ? L"POST" : L"GET", path.c_str(), nullptr,
                                       WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, target.Secure() ? WINHTTP_FLAG_SECURE : 0);
  if (!handles.request) {
    error = FailureFor(GetLastError(), dog.reason(), false, report);
    return Hop::kFailed;
  }
  DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
  WinHttpSetOption(handles.request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
  // The session's cookie jar would hand one hop's cookies to the next.
  DWORD features = WINHTTP_DISABLE_COOKIES;
  WinHttpSetOption(handles.request, WINHTTP_OPTION_DISABLE_FEATURE, &features, sizeof(features));

  std::wstring headers;
  if (send_headers) {
    for (const HttpHeader& header : options.headers) {
      headers += Widen(header.name + ": " + header.value + "\r\n");
    }
  }
  if (post) {
    headers += Widen("Content-Type: " + post->content_type + "\r\n");
  }
  // WinHTTP only reads the request body during the call.
  void* data = post && !post->data->empty() ? const_cast<char*>(post->data->data()) : WINHTTP_NO_REQUEST_DATA;
  const DWORD size = post ? DWORD(post->data->size()) : 0;

  dog.Arm(handles.request, options.connect_timeout_ms + options.receive_timeout_ms);
  if (!WinHttpSendRequest(handles.request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                          DWORD(headers.size()), data, size, size, 0) ||
      !WinHttpReceiveResponse(handles.request, nullptr)) {
    error = FailureFor(GetLastError(), dog.reason(), false, report);
    return Hop::kFailed;
  }
  DWORD code = 0;
  DWORD length = sizeof(code);
  if (!WinHttpQueryHeaders(handles.request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                           WINHTTP_HEADER_NAME_BY_INDEX, &code, &length, WINHTTP_NO_HEADER_INDEX)) {
    error = FailureFor(GetLastError(), dog.reason(), false, report);
    return Hop::kFailed;
  }
  report.status = int(code);
  dog.Touch(options.receive_timeout_ms);

  if (IsRedirectStatus(report.status)) {
    location = Narrow(QueryHeader(handles.request, WINHTTP_QUERY_LOCATION));
    if (location.empty()) {
      error = StatusError(report);
      return Hop::kFailed;
    }
    return Hop::kRedirect;
  }
  if (report.status != 200) {
    error = StatusError(report);
    report.retry_after_ms = RetryAfterMs(Narrow(QueryHeader(handles.request, WINHTTP_QUERY_RETRY_AFTER)));
    return Hop::kFailed;
  }

  if (!ResponseLength(handles.request, report.expected)) {
    error = kInvalidResponse;
    return Hop::kFailed;
  }
  if (options.max_bytes > 0 && report.expected > options.max_bytes) {
    error = kTooMuch;
    return Hop::kFailed;
  }

  std::vector<char> buffer(size_t(64) << 10);
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(handles.request, &available)) {
      error = FailureFor(GetLastError(), dog.reason(), true, report);
      return Hop::kFailed;
    }
    if (available == 0) {
      break;
    }
    available = std::min<DWORD>(available, DWORD(buffer.size()));
    if (options.max_bytes > 0 && report.bytes + static_cast<long long>(available) > options.max_bytes) {
      error = kTooMuch;
      return Hop::kFailed;
    }
    DWORD read = 0;
    if (!WinHttpReadData(handles.request, buffer.data(), available, &read)) {
      error = FailureFor(GetLastError(), dog.reason(), true, report);
      return Hop::kFailed;
    }
    if (read == 0) {
      break;
    }
    dog.Touch(options.receive_timeout_ms);
    if (!sink(buffer.data(), read)) {
      error = kNotSaved;
      return Hop::kFailed;
    }
    report.bytes += read;
    if (task) {
      task->Progress(report.bytes, ProgressTotal(options, report));
    }
  }
  if (report.expected >= 0 && report.bytes != report.expected) {
    report.interrupted = true;
    report.transient = true;
    error = kInterrupted;
    return Hop::kFailed;
  }
  return Hop::kDone;
}

std::string Attempt(const ParsedUrl& first, const PostBody* post, const Sink& sink, Task* task,
                    const HttpOptions& options, HttpReport& report, Clock::time_point started) {
  const std::wstring user_agent = Widen(options.user_agent);
  if (user_agent.empty()) {
    return kBadAddress;
  }
  Watchdog dog(task, TotalDeadline(options, started));
  HINTERNET session = WinHttpOpen(user_agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
  if (!session) {
    report.system_error = GetLastError();
    return "Could not start the download.";
  }
  WinHttpSetTimeouts(session, options.connect_timeout_ms, options.connect_timeout_ms, options.receive_timeout_ms,
                     options.receive_timeout_ms);

  const std::string error = FollowRedirects(
      first, options, report, started,
      [&](const ParsedUrl& target, bool same_origin, std::string& hop_error, std::string& location) {
        return FetchHop(session, dog, target, same_origin, options, post, sink, task, report, hop_error, location);
      });
  WinHttpCloseHandle(session);
  return error;
}

unsigned long ProcessId() { return GetCurrentProcessId(); }

unsigned long LastSystemError() { return GetLastError(); }

bool IsBusy(unsigned long error) {
  return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
}

// Symbolic links and junctions; other reparse points (cloud placeholders, deduplicated files) are ordinary files.
bool IsLink(const std::string& utf8_path) {
  WIN32_FIND_DATAW data;
  const HANDLE found = FindFirstFileW(Widen(utf8_path).c_str(), &data);
  if (found == INVALID_HANDLE_VALUE) {
    return false;
  }
  FindClose(found);
  return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
         (data.dwReserved0 == IO_REPARSE_TAG_SYMLINK || data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);
}

bool Truncate(FILE* file) { return _chsize_s(_fileno(file), 0) == 0; }

// Opened without sharing and deleted on close, so a second writer in any process is refused and a crash leaves
// nothing behind.
class DestinationLock {
 public:
  explicit DestinationLock(const std::string& lock_path) {
    if (IsLink(lock_path)) {
      return;
    }
    handle_ = CreateFileW(Widen(lock_path).c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                          FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    error_ = handle_ == INVALID_HANDLE_VALUE ? GetLastError() : 0;
  }
  ~DestinationLock() {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
    }
  }
  DestinationLock(const DestinationLock&) = delete;
  DestinationLock& operator=(const DestinationLock&) = delete;

  bool held() const { return handle_ != INVALID_HANDLE_VALUE; }
  bool busy() const { return error_ == ERROR_SHARING_VIOLATION; }
  unsigned long error() const { return error_; }

 private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
  unsigned long error_ = 0;
};

}  // namespace

#else

namespace {

long long Seconds(int milliseconds) {
  if (milliseconds <= 0) {
    return 0;
  }
  return std::max<long long>(1, (static_cast<long long>(milliseconds) + 999) / 1000);
}

struct Child {
  pid_t pid = -1;
  int out = -1;
  int err = -1;

  ~Child() {
    if (out >= 0) {
      close(out);
    }
    if (err >= 0) {
      close(err);
    }
    if (pid > 0) {
      kill(pid, SIGKILL);
      Reap();
    }
  }
  int Wait() {
    const int status = Reap();
    return status >= 0 && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }

 private:
  int Reap() {
    if (pid <= 0) {
      return -1;
    }
    int status = 0;
    pid_t result;
    do {
      result = waitpid(pid, &status, 0);
    } while (result < 0 && errno == EINTR);
    pid = -1;
    return result > 0 ? status : -1;
  }
};

// The descriptor a POST body is handed to curl on (@/dev/fd/3).
constexpr int kBodyDescriptor = 3;

#if defined(__linux__)
// The body in an anonymous in-memory file, rewound; -1 when it cannot be made.
int BodyFile(const std::string& body) {
  const int descriptor = memfd_create("trg-post", MFD_CLOEXEC);
  if (descriptor < 0) {
    return -1;
  }
  size_t written = 0;
  while (written < body.size()) {
    const ssize_t count = write(descriptor, body.data() + written, body.size() - written);
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count <= 0) {
      close(descriptor);
      return -1;
    }
    written += size_t(count);
  }
  if (lseek(descriptor, 0, SEEK_SET) != 0) {
    close(descriptor);
    return -1;
  }
  return descriptor;
}
#endif

// `body` (or -1) becomes the child's kBodyDescriptor; every other descriptor of this process stays closed in curl.
bool SpawnCurl(const std::vector<std::string>& arguments, Child& child, int body = -1) {
  // dup2 onto itself would leave close-on-exec set, so a body already on kBodyDescriptor moves first.
  int moved = -1;
  if (body == kBodyDescriptor) {
    moved = fcntl(body, F_DUPFD_CLOEXEC, kBodyDescriptor + 1);
    if (moved < 0) {
      return false;
    }
    body = moved;
  }
  struct Moved {
    int descriptor;
    ~Moved() {
      if (descriptor >= 0) {
        close(descriptor);
      }
    }
  } moved_guard{moved};
  int out[2];
  int err[2];
  if (pipe(out) != 0) {
    return false;
  }
  if (pipe(err) != 0) {
    close(out[0]);
    close(out[1]);
    return false;
  }
  for (const int descriptor : {out[0], err[0]}) {
    fcntl(descriptor, F_SETFD, FD_CLOEXEC);
  }
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
  posix_spawn_file_actions_adddup2(&actions, err[1], STDERR_FILENO);
  posix_spawn_file_actions_addclose(&actions, out[1]);
  posix_spawn_file_actions_addclose(&actions, err[1]);
  if (body >= 0) {
    posix_spawn_file_actions_adddup2(&actions, body, kBodyDescriptor);
  }

  std::vector<std::string> storage = {"curl"};
  storage.insert(storage.end(), arguments.begin(), arguments.end());
  std::vector<char*> argv;
  for (std::string& argument : storage) {
    argv.push_back(argument.data());
  }
  argv.push_back(nullptr);

  pid_t pid = 0;
  const int result = posix_spawnp(&pid, "curl", &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(out[1]);
  close(err[1]);
  if (result != 0) {
    close(out[0]);
    close(err[0]);
    return false;
  }
  child.pid = pid;
  child.out = out[0];
  child.err = err[0];
  return true;
}

constexpr const char* kResultMarker = "CFBHTTP ";
constexpr size_t kHoldBytes = size_t(64) << 10;

int ResultStatus(const std::string& text) {
  const size_t at = text.rfind(kResultMarker);
  return at == std::string::npos ? 0 : std::atoi(text.c_str() + at + std::char_traits<char>::length(kResultMarker));
}

struct ResponseHead {
  int status = 0;
  bool complete = false;
  bool transfer_coded = false;
  std::vector<std::string> lengths;
  std::string location;
  std::string retry_after;
};

// The response headers curl dumps to stderr (-D). The last block is this hop's own response, past any 1xx block.
ResponseHead LastResponseHead(const std::string& text) {
  ResponseHead head;
  size_t at = 0;
  for (size_t end; (end = text.find('\n', at)) != std::string::npos; at = end + 1) {
    std::string line = text.substr(at, end - at);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.rfind("HTTP/", 0) == 0) {
      head = ResponseHead{};
      const size_t space = line.find(' ');
      head.status = space == std::string::npos ? 0 : std::atoi(line.c_str() + space + 1);
    } else if (head.status != 0 && !head.complete) {
      const size_t colon = line.find(':');
      if (line.empty()) {
        head.complete = true;
      } else if (colon != std::string::npos) {
        const std::string name = Lower(line.substr(0, colon));
        std::string value = line.substr(colon + 1);
        value.erase(0, value.find_first_not_of(" \t"));
        value.erase(value.find_last_not_of(" \t") + 1);
        if (name == "content-length") {
          head.lengths.push_back(value);
        } else if (name == "transfer-encoding") {
          head.transfer_coded = true;
        } else if (name == "location" && head.location.empty()) {
          head.location = value;
        } else if (name == "retry-after" && head.retry_after.empty()) {
          head.retry_after = value;
        }
      }
    }
  }
  return head;
}

// One request without curl's own redirect handling. The body reaches the caller's sink only once the headers show a
// 200 whose framing is sound, so a redirect's or a refusal's body never does.
Hop FetchHop(const std::string& url, const ParsedUrl& target, bool send_headers, Clock::time_point started,
             const HttpOptions& options, const PostBody* post, const Sink& sink, Task* task, HttpReport& report,
             std::string& error, std::string& location) {
  report.host = target.host;
  report.status = 0;
  report.expected = -1;
  report.system_error = 0;

  // -q must stay first: it keeps a user's .curlrc from turning off certificate checks or following redirects.
  // Without -f the headers of a refusal arrive too, Retry-After among them; a proxy's own CONNECT answer would read
  // as this response, so it is left out.
  std::vector<std::string> arguments = {
      "-q", "-sS", "-N", "--proto", target.Secure() ? "=https" : "=http", "--connect-timeout",
      std::to_string(Seconds(options.connect_timeout_ms)), "--speed-limit", "1", "--speed-time",
      std::to_string(Seconds(options.receive_timeout_ms)), "-A", options.user_agent, "--suppress-connect-headers",
      "-D", "/dev/stderr", "-w",
      "%{stderr}" + std::string(kResultMarker) + "%{http_code}\\n"};
  if (options.total_timeout_ms > 0) {
    const long long remaining = options.total_timeout_ms - ElapsedMs(started);
    arguments.push_back("--max-time");
    arguments.push_back(std::to_string(Seconds(int(std::max<long long>(remaining, 1)))));
  }
  if (send_headers) {
    for (const HttpHeader& header : options.headers) {
      arguments.push_back("-H");
      arguments.push_back(header.name + ": " + header.value);
    }
  }
  int body = -1;
  if (post) {
#if defined(__linux__)
    body = BodyFile(*post->data);
#endif
    if (body < 0) {
      report.system_error = static_cast<unsigned long>(errno);
      error = "The request could not be prepared.";
      return Hop::kFailed;
    }
    // --data-binary sends the bytes unchanged; an empty Expect keeps curl from waiting on 100-continue.
    arguments.insert(arguments.end(), {"--data-binary", "@/dev/fd/" + std::to_string(kBodyDescriptor), "-H",
                                       "Content-Type: " + post->content_type, "-H", "Expect:"});
  }
  arguments.push_back("--");
  arguments.push_back(url);

  Child child;
  const bool spawned = SpawnCurl(arguments, child, body);
  if (body >= 0) {
    close(body);
  }
  if (!spawned) {
    error = "curl is needed to download. Install it with your package manager.";
    return Hop::kFailed;
  }

  const Clock::time_point total_deadline = TotalDeadline(options, started);
  Clock::time_point stage_deadline = Clock::now() + std::chrono::milliseconds(options.connect_timeout_ms +
                                                                              options.receive_timeout_ms);
  std::string diagnostics;
  std::string held;
  bool accepted = false;
  bool receiving = false;
  bool out_open = true;
  bool err_open = true;
  std::vector<char> buffer(size_t(1) << 16);

  const auto deliver = [&](const char* data, size_t size) {
    if (options.max_bytes > 0 && report.bytes + static_cast<long long>(size) > options.max_bytes) {
      error = kTooMuch;
      return false;
    }
    if (!sink(data, size)) {
      error = kNotSaved;
      return false;
    }
    report.bytes += static_cast<long long>(size);
    if (task) {
      task->Progress(report.bytes, ProgressTotal(options, report));
    }
    return true;
  };
  // False once the headers have settled the hop without a body to keep: `ended` says how.
  Hop ended = Hop::kFailed;
  const auto read_head = [&] {
    if (accepted) {
      return true;
    }
    const ResponseHead head = LastResponseHead(diagnostics);
    if (!head.complete || head.status < 200) {
      return true;
    }
    report.status = head.status;
    if (IsRedirectStatus(head.status) && !head.location.empty()) {
      location = head.location;
      ended = Hop::kRedirect;
    } else if (head.status != 200) {
      error = StatusError(report);
      report.retry_after_ms = RetryAfterMs(head.retry_after);
    } else if ((!head.lengths.empty() && head.transfer_coded) ||
               !ParseContentLength(head.lengths, report.expected)) {
      report.expected = -1;
      error = kInvalidResponse;
    } else if (options.max_bytes > 0 && report.expected > options.max_bytes) {
      error = kTooMuch;
    } else {
      accepted = true;
    }
    return accepted;
  };

  while (out_open || err_open) {
    pollfd fds[2] = {{out_open ? child.out : -1, POLLIN, 0}, {err_open ? child.err : -1, POLLIN, 0}};
    const int ready = poll(fds, 2, 100);
    // Returning lets ~Child kill curl first; waiting for it while its pipe is no longer read could block forever.
    if (ready < 0 && errno != EINTR) {
      report.system_error = static_cast<unsigned long>(errno);
      report.transient = true;
      error = receiving ? kInterrupted : kUnreachable;
      return Hop::kFailed;
    }
    const auto now = Clock::now();
    if (task && task->cancelled()) {
      report.cancelled = true;
      error = "Cancelled.";
      return Hop::kFailed;
    }
    if (now >= total_deadline || now >= stage_deadline) {
      report.timed_out = true;
      report.transient = true;
      error = kTooSlow;
      return Hop::kFailed;
    }
    if (ready <= 0) {
      continue;
    }
    if (out_open && (fds[0].revents & (POLLIN | POLLHUP | POLLERR))) {
      const ssize_t count = read(child.out, buffer.data(), buffer.size());
      if (count > 0) {
        receiving = true;
        stage_deadline = now + std::chrono::milliseconds(options.receive_timeout_ms);
        held.append(buffer.data(), size_t(count));
      } else if (count == 0 || errno != EINTR) {
        out_open = false;
      }
    }
    if (err_open && (fds[1].revents & (POLLIN | POLLHUP | POLLERR))) {
      const ssize_t count = read(child.err, buffer.data(), buffer.size());
      if (count > 0) {
        if (diagnostics.size() < (size_t(1) << 16)) {
          diagnostics.append(buffer.data(), size_t(count));
        }
        if (!read_head()) {
          return ended;
        }
      } else if (count == 0 || errno != EINTR) {
        err_open = false;
      }
    }
    if (accepted && !held.empty()) {
      if (!deliver(held.data(), held.size())) {
        return Hop::kFailed;
      }
      held.clear();
    } else if (held.size() > kHoldBytes) {
      // curl writes the headers before the body, so this much body without them is not a response to trust.
      error = kInvalidResponse;
      return Hop::kFailed;
    }
  }

  const int exit_code = child.Wait();
  report.status = ResultStatus(diagnostics);
  report.system_error = static_cast<unsigned long>(exit_code < 0 ? 0 : exit_code);

  if (exit_code == 0) {
    if (!accepted) {
      error = report.status != 200 ? StatusError(report) : std::string(kInvalidResponse);
      return Hop::kFailed;
    }
    if (report.expected >= 0 && report.bytes != report.expected) {
      report.interrupted = true;
      report.transient = true;
      error = kInterrupted;
      return Hop::kFailed;
    }
    return Hop::kDone;
  }
  switch (exit_code) {
    case 8:
      error = kInvalidResponse;
      break;
    case 28:
      report.timed_out = true;
      report.transient = true;
      error = kTooSlow;
      break;
    case 18:
    case 52:
    case 55:
    case 56:
      report.interrupted = true;
      report.transient = true;
      error = receiving ? kInterrupted : kUnreachable;
      break;
    case 1:
    case 3:
    case 35:
    case 51:
    case 58:
    case 60:
    case 77:
      error = kUnreachable;
      break;
    default:
      report.transient = true;
      error = receiving ? kInterrupted : kUnreachable;
      break;
  }
  return Hop::kFailed;
}

std::string Attempt(const ParsedUrl& first, const PostBody* post, const Sink& sink, Task* task,
                    const HttpOptions& options, HttpReport& report, Clock::time_point started) {
  return FollowRedirects(
      first, options, report, started,
      [&](const ParsedUrl& target, bool same_origin, std::string& error, std::string& location) {
        return FetchHop(target.Origin() + target.target, target, same_origin, started, options, post, sink, task,
                        report, error, location);
      });
}

unsigned long ProcessId() { return static_cast<unsigned long>(getpid()); }

unsigned long LastSystemError() { return static_cast<unsigned long>(errno); }

bool IsBusy(unsigned long error) { return error == EBUSY; }

bool IsLink(const std::string& utf8_path) {
  struct stat info;
  return lstat(utf8_path.c_str(), &info) == 0 && S_ISLNK(info.st_mode);
}

bool Truncate(FILE* file) { return ftruncate(fileno(file), 0) == 0; }

class DestinationLock {
 public:
  // The owner unlinks the file before unlocking, so a lock only counts while the path still names the locked file.
  explicit DestinationLock(const std::string& lock_path) : path_(lock_path) {
    for (int attempt = 0; attempt < 8; ++attempt) {
      descriptor_ = open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
      if (descriptor_ < 0 || flock(descriptor_, LOCK_EX | LOCK_NB) != 0) {
        error_ = static_cast<unsigned long>(errno);
        if (descriptor_ >= 0) {
          close(descriptor_);
          descriptor_ = -1;
        }
        return;
      }
      struct stat locked, named;
      if (fstat(descriptor_, &locked) == 0 && lstat(lock_path.c_str(), &named) == 0 && locked.st_dev == named.st_dev &&
          locked.st_ino == named.st_ino) {
        return;
      }
      close(descriptor_);
      descriptor_ = -1;
    }
    error_ = static_cast<unsigned long>(EWOULDBLOCK);
  }
  ~DestinationLock() {
    if (descriptor_ >= 0) {
      unlink(path_.c_str());
      close(descriptor_);
    }
  }
  DestinationLock(const DestinationLock&) = delete;
  DestinationLock& operator=(const DestinationLock&) = delete;

  bool held() const { return descriptor_ >= 0; }
  bool busy() const { return error_ == static_cast<unsigned long>(EWOULDBLOCK); }
  unsigned long error() const { return error_; }

 private:
  std::string path_;
  int descriptor_ = -1;
  unsigned long error_ = 0;
};

}  // namespace

#endif

namespace {

// -1 when the failure is not worth repeating, or the server asks for a longer wait than the caller allows.
long long RetryDelayMs(const HttpOptions& options, const HttpReport& report, int attempt) {
  if (!report.transient || report.cancelled || attempt > options.max_retries ||
      report.retry_after_ms > options.max_retry_delay_ms) {
    return -1;
  }
  const long long backoff = std::min<long long>(static_cast<long long>(options.retry_delay_ms) << (attempt - 1),
                                                options.max_retry_delay_ms);
  return std::max(backoff, report.retry_after_ms);
}

// False when the task is cancelled while waiting.
bool Backoff(Task* task, long long delay_ms) {
  const auto until = Clock::now() + std::chrono::milliseconds(delay_ms);
  while (!(task && task->cancelled())) {
    const auto now = Clock::now();
    if (now >= until) {
      return true;
    }
    std::this_thread::sleep_for(std::min<Clock::duration>(until - now, std::chrono::milliseconds(20)));
  }
  return false;
}

// `restart` discards what a failed attempt delivered before the next one begins.
std::string Transfer(const std::string& url, const Sink& sink, const std::function<bool()>& restart, Task* task,
                     const HttpOptions& options, const PostBody* post = nullptr) {
  HttpReport local;
  HttpReport& report = options.report ? *options.report : local;
  report = HttpReport{};
  if (!ValidOptions(options)) {
    return "The request headers are not valid.";
  }
  if (!ValidLimits(options)) {
    report.reason = "policy";
    return kBadLimits;
  }
  ParsedUrl first;
  if (!ParseUrl(url, first)) {
    return kBadAddress;
  }
  const auto started = Clock::now();
  const auto deadline = TotalDeadline(options, started);
  for (int attempt = 1;; ++attempt) {
    report = HttpReport{};
    report.host = first.host;
    report.attempts = attempt;
    std::string error = Attempt(first, post, sink, task, options, report, started);
    if (error.empty()) {
      return error;
    }
    const long long delay = RetryDelayMs(options, report, attempt);
    if (delay < 0 || Clock::now() + std::chrono::milliseconds(delay) >= deadline || !restart()) {
      return error;
    }
    if (options.log) {
      options.log("http " + OperationName(options) + ": retry attempt=" + std::to_string(attempt + 1) +
                  " delay_ms=" + std::to_string(delay) + " after=" + report.reason);
    }
    if (!Backoff(task, delay)) {
      report.cancelled = true;
      report.reason = "cancelled";
      LogResult(options, report, "failed", started);
      return "Cancelled.";
    }
  }
}

}  // namespace

std::string RedirectTarget(const std::string& from, const std::string& location, std::string& next) {
  next.clear();
  ParsedUrl current;
  ParsedUrl target;
  if (!ParseUrl(from, current)) {
    return kBadAddress;
  }
  if (const char* refused = RedirectError(current, location, target)) {
    return refused;
  }
  next = target.Origin() + target.target;
  return {};
}

bool SameOrigin(const std::string& a, const std::string& b) {
  ParsedUrl first;
  ParsedUrl second;
  return ParseUrl(a, first) && ParseUrl(b, second) && first.SameOrigin(second);
}

std::string HttpGet(const std::string& url, std::string& out, Task* task, const HttpOptions& options) {
  out.clear();
  const Sink sink = [&out](const char* data, size_t size) {
    out.append(data, size);
    return true;
  };
  const auto restart = [&out] {
    out.clear();
    return true;
  };
  std::string error = Transfer(url, sink, restart, task, options);
  if (!error.empty()) {
    out.clear();
  }
  return error;
}

std::string HttpPost(const std::string& url, const std::string& body, const std::string& content_type,
                     std::string& out, Task* task, const HttpOptions& options) {
  out.clear();
#if defined(_WIN32) || defined(__linux__)
  if (content_type.empty() || content_type.find_first_of("\r\n") != std::string::npos
#if defined(_WIN32)
      || body.size() > std::numeric_limits<DWORD>::max()
#endif
  ) {
    return "The request is not valid.";
  }
  HttpOptions post_options = options;
  post_options.max_redirects = 0;
  const PostBody post{&body, content_type};
  const Sink sink = [&out](const char* data, size_t size) {
    out.append(data, size);
    return true;
  };
  const auto restart = [&out] {
    out.clear();
    return true;
  };
  std::string error = Transfer(url, sink, restart, task, post_options, &post);
  if (!error.empty()) {
    out.clear();
  }
  return error;
#else
  (void)url;
  (void)body;
  (void)content_type;
  (void)task;
  if (options.report) {
    *options.report = HttpReport{};
    options.report->reason = "unsupported";
  }
  return "Sending is not available on this platform yet.";
#endif
}

namespace {

std::string LocalFailure(const HttpOptions& options, HttpReport& report, const char* stage, unsigned long code,
                         const char* reason, std::string error) {
  report.reason = reason;
  report.system_error = code;
  if (options.log) {
    options.log("download " + OperationName(options) + ": failed stage=" + stage + " error=" + std::to_string(code) +
                " reason=" + reason);
  }
  return error;
}

// Virus scanners, indexers and a simultaneous download hold a file for moments; a few short tries ride that out.
// Returns 0, or the system error of the last try.
unsigned long Publish(const std::string& part, const std::string& utf8_path) {
  for (int attempt = 1;; ++attempt) {
    if (MoveFileOver(part, utf8_path)) {
      return 0;
    }
    const unsigned long error = LastSystemError();
    if (attempt == 10 || !IsBusy(error)) {
      return error != 0 ? error : 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
}

bool IsPlainFileName(const std::string& utf8_path) {
  const std::string name = std::filesystem::u8path(utf8_path).filename().u8string();
  return !name.empty() && name != "." && name != "..";
}

}  // namespace

std::string DownloadFile(Task& task, const std::string& url, const std::string& utf8_path,
                         const HttpOptions& options) {
  HttpOptions transfer = options;
  HttpReport local;
  if (!transfer.report) {
    transfer.report = &local;
  }
  HttpReport& report = *transfer.report;
  report = HttpReport{};
  if (!ValidLimits(options)) {
    report.reason = "policy";
    return kBadLimits;
  }
  const std::string write_error = "Cannot write " + utf8_path + ".";
  if (!IsPlainFileName(utf8_path) || IsLink(utf8_path)) {
    return LocalFailure(options, report, "destination", 0, "file", write_error);
  }
  const DestinationLock lock(utf8_path + ".download-lock");
  if (!lock.held()) {
    return lock.busy() ? LocalFailure(options, report, "lock", lock.error(), "busy", kBusy)
                       : LocalFailure(options, report, "lock", lock.error(), "file", write_error);
  }

  // Created here, never reused: an existing name belongs to another attempt or was planted.
  std::string part;
  FILE* file = nullptr;
  int open_error = 0;
  for (int attempt = 0; attempt < 100 && !file; ++attempt) {
    part = utf8_path + "." + std::to_string(ProcessId()) + "-" + std::to_string(g_part_sequence++) + ".part";
    errno = 0;
    file = OpenFile(part, "wbx");
    open_error = errno;
    if (!file && open_error != EEXIST) {
      break;
    }
  }
  if (!file) {
    return LocalFailure(options, report, "create", static_cast<unsigned long>(open_error), "file", write_error);
  }

  int write_errno = 0;
  const Sink sink = [&](const char* data, size_t size) {
    if (std::fwrite(data, 1, size, file) != size) {
      write_errno = errno != 0 ? errno : EIO;
      return false;
    }
    return true;
  };
  const auto restart = [file] {
    if (std::fflush(file) != 0 || !Truncate(file)) {
      return false;
    }
    std::rewind(file);
    return true;
  };
  std::string error = Transfer(url, sink, restart, &task, transfer);
  const bool closed = std::fclose(file) == 0;
  const int close_errno = errno;
  if (write_errno != 0) {
    error = LocalFailure(options, report, "write", static_cast<unsigned long>(write_errno), "file", write_error);
  } else if (error.empty() && !closed) {
    error = LocalFailure(options, report, "write", static_cast<unsigned long>(close_errno), "file", write_error);
  } else if (error.empty() && task.cancelled()) {
    report.cancelled = true;
    error = LocalFailure(options, report, "verify", 0, "cancelled", "Cancelled.");
  } else if (error.empty() && options.verify) {
    if (std::string rejected = options.verify(part); !rejected.empty()) {
      error = LocalFailure(options, report, "verify", 0, "integrity", std::move(rejected));
    }
  }
  if (error.empty()) {
    if (const unsigned long failure = Publish(part, utf8_path); failure != 0) {
      error = LocalFailure(options, report, "replace", failure, "file", write_error);
    }
  }
  if (!error.empty()) {
    RemoveFile(part);
  }
  return error;
}

}  // namespace trg
