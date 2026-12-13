#include "core/cd_install.h"

#include <cctype>

namespace sk {

std::string InstallerConfig(bool captions) {
    std::string text = "CD=D:\\\r\nreverse=0\r\nfull=1\r\nsound=E016\r\nmusic=A009\r\nsoundio=220\r\nmusicio=388\r\ndma=1\r\n"
                       "irq=7\r\nvideo=svga\r\ninput=keyboard\r\nvidspeed=fast\r\n";
    text += captions ? "caption_on_\r\n" : "#caption_on_\r\n";
    text += "sfx_vol=9\r\nmusic_vol=9\r\nbrightness=0\r\nmouse_sen=5\r\nMOUSE_OPTION=B\r\n#MUSIC_DISABLED\r\n#SFX_DISABLED\r\n";
    return text;
}

bool IsGroupFileName(const std::string& name) {
    if (name.size() != 7) return false;
    for (size_t i = 0; i < 5; ++i)
        if (std::toupper(static_cast<unsigned char>(name[i])) != "GROUP"[i]) return false;
    return std::isdigit(static_cast<unsigned char>(name[5])) && std::isdigit(static_cast<unsigned char>(name[6]));
}

bool GroupHeaderSize(const std::vector<uint8_t>& head, long long group_size, uint64_t* header) {
    if (head.size() < 2 || group_size < 2) return false;
    const uint64_t count = static_cast<uint64_t>(head[0]) | static_cast<uint64_t>(head[1]) << 8;
    *header = 2 + 22 * count;
    return count > 0 && *header <= static_cast<uint64_t>(group_size);
}

}
