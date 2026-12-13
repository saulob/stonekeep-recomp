// What the original installer (INSTALL.EXE, then SETUP.EXE) puts on the hard disk, made from the CD's own files: a
// full install's DATA\GROUPnn, each the CD group without its header, and the CONFIG that SETUP writes.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sk {

// SETUP.EXE's CONFIG for a full install from drive D:, the drive the runtime gives the CD.
std::string InstallerConfig(bool captions);

// "GROUP01".."GROUP99", any case.
bool IsGroupFileName(const std::string& name);

// The size of a CD group's header (u16 count, then 22-byte entries), which the hard-disk copy leaves out: the 1.2 code
// reads the directory from the CD and the rest from DATA\GROUPnn when it is there. False when `head` (the group's first
// two bytes) names a header longer than the group.
bool GroupHeaderSize(const std::vector<uint8_t>& head, long long group_size, uint64_t* header);

}
