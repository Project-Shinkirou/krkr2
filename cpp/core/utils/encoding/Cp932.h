#pragma once

#include <cstddef>
#include <string>
#include <string_view>

extern "C" int cp932_mbtowc(unsigned short *wc, const unsigned char *s,
                             std::size_t size);

inline bool TVPDecodeCp932(std::string_view bytes, std::u16string &decoded) {
    decoded.clear();
    decoded.reserve(bytes.size());
    const auto *data = reinterpret_cast<const unsigned char *>(bytes.data());
    for(std::size_t pos = 0; pos < bytes.size();) {
        unsigned short wc;
        const int used = cp932_mbtowc(&wc, data + pos, bytes.size() - pos);
        if(used < 0) {
            decoded.clear();
            return false;
        }
        decoded.push_back(static_cast<char16_t>(wc));
        pos += used;
    }
    return true;
}
