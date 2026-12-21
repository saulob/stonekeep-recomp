// A folder of its own for a test's files, made and removed by isolation::IsolatedTempDir. Without one the program stops as BLOCKED:
// it never works in a system folder, in the checkout or in a folder that was not made for it.
#pragma once

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>

#include "test_isolation.h"

namespace isolation {

class FixtureFolder {
 public:
  FixtureFolder(std::string_view tag, const std::filesystem::path& repo_root) : dir_(tag, repo_root) {
    if (!dir_.ok()) {
      std::printf("BLOCKED: no isolated temporary folder for these tests\n");
      std::exit(kBlockedExitCode);
    }
  }

  const std::filesystem::path& path() const { return dir_.path(); }

 private:
  IsolatedTempDir dir_;
};

}  // namespace isolation
