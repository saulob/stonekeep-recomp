// A synthetic gameinfo.sav laid out at the offsets SK.EXE writes and UGE's Stonekeep module documents; no real save is used.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fixture {

constexpr size_t kMember = 1231;
constexpr size_t kDrakeStrength = 304;
constexpr size_t kDrakeHp = 340;
constexpr size_t kDrakeMaxHp = 342;
constexpr size_t kDrakeSkills = 344; // Missile, Axe, Brawl, Dagger, Hammer, Polearm, Sword, Shield, Stealth, Magick
constexpr size_t kStats = 15 + 0x10D;

inline void PutWord(std::vector<uint8_t>& bytes, size_t offset, int value) {
    const uint16_t word = uint16_t(int16_t(value));
    bytes[offset] = uint8_t(word & 0xFF);
    bytes[offset + 1] = uint8_t(word >> 8);
}

inline int GetWord(const std::vector<uint8_t>& bytes, size_t offset) {
    return int(int16_t(uint16_t(bytes[offset] | (bytes[offset + 1] << 8))));
}

inline size_t Stats(int member) { return kStats + size_t(member) * kMember; }
inline size_t Attribute(int member, int attribute) { return Stats(member) + 0x14 + size_t(attribute) * 12; }
inline size_t Skill(int member, int skill) { return Stats(member) + 0x3C + size_t(skill) * 6; }

// Farli (8) to Wahooka (14): the skill copied to the first value and the two skills added for the second.
inline void CompanionValues(std::vector<uint8_t>& bytes, int member) {
    static const int kPairs[7][3] = {{4, 7, 1}, {1, 7, 4}, {3, 1, 7}, {3, 5, 6}, {0, 7, 9}, {9, 6, 7}, {9, 7, 6}};
    const int type = GetWord(bytes, 15 + size_t(member) * kMember);
    if (type < 8 || type > 14) return;
    const int* pair = kPairs[type - 8];
    PutWord(bytes, Stats(member) + 0x168, GetWord(bytes, Skill(member, pair[0])));
    PutWord(bytes, Stats(member) + 0x16A, GetWord(bytes, Skill(member, pair[1])) + GetWord(bytes, Skill(member, pair[2])));
}

inline std::vector<uint8_t> GameInfo(const std::vector<int>& party = {7, 8, -1, -1}, size_t size = 6000) {
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; ++i) bytes[i] = uint8_t(i * 31 + 7);
    PutWord(bytes, 0, 1);
    std::memcpy(bytes.data() + 2, "1.05", 5);
    PutWord(bytes, 7, 12);
    PutWord(bytes, 9, 10);
    PutWord(bytes, 11, 2);
    PutWord(bytes, 13, 15);
    for (int member = 0; member < 4; ++member) {
        const int type = member < int(party.size()) ? party[size_t(member)] : -1;
        PutWord(bytes, 15 + size_t(member) * kMember, type);
        for (int attribute = 0; attribute < 3; ++attribute) {
            const size_t record = Attribute(member, attribute);
            PutWord(bytes, record, 3);
            PutWord(bytes, record + 2, 7);
            PutWord(bytes, record + 4, 200);
            PutWord(bytes, record + 6, 3);
            std::memset(bytes.data() + record + 8, 0, 4);
        }
        PutWord(bytes, Stats(member) + 0x38, 60);
        PutWord(bytes, Stats(member) + 0x3A, 80);
        for (int skill = 0; skill < 10; ++skill) {
            PutWord(bytes, Skill(member, skill), skill % 4);
            PutWord(bytes, Skill(member, skill) + 2, 1);
            PutWord(bytes, Skill(member, skill) + 4, 100);
        }
        CompanionValues(bytes, member);
    }
    return bytes;
}

inline void WriteFile(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

inline void WriteFile(const std::filesystem::path& path, const std::string& text) {
    WriteFile(path, std::vector<uint8_t>(text.begin(), text.end()));
}

// A slot as the game leaves it: the party file, the save's name and a few of the other files.
inline void WriteSlot(const std::filesystem::path& folder, const std::string& name, const std::vector<uint8_t>& game_info) {
    WriteFile(folder / "gameinfo.sav", game_info);
    std::vector<uint8_t> dat(4300, 0);
    std::memcpy(dat.data(), name.data(), std::min<size_t>(name.size(), 255));
    WriteFile(folder / "gameinfo.dat", dat);
    WriteFile(folder / "bmap.dat", std::string(512, 'b'));
    WriteFile(folder / "level01.SAV", std::string(300, 'l'));
}

} // namespace fixture
