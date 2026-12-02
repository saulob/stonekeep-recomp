#pragma once

namespace trg {

// The page a frame draws. Requests made while a frame is being drawn wait for
// Commit() at the start of the next one, so every part of a frame sees one page.
class PageNavigation {
 public:
  PageNavigation() = default;
  explicit PageNavigation(int page) : current_(page) {}

  int current() const { return current_; }
  void Request(int page) { pending_ = page; }

  // True when a request was waiting, even for the current page.
  bool Commit() {
    if (pending_ < 0) return false;
    current_ = pending_;
    pending_ = -1;
    return true;
  }

 private:
  int current_ = 0;
  int pending_ = -1;
};

}  // namespace trg
