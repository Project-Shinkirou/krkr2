#include "NativeFrame.h"
#include <array>

struct Texture {
    int reads = 0, pitch = 6;
    bool resize = false;
    unsigned GetWidth() const { return 1; }
    unsigned GetHeight() const { return 2; }
    int GetPitch() const { return pitch; }
    const void *GetPixelData() {
        static const unsigned char data[]{1,2,3,4,99,99,5,6,7,8,99,99};
        ++reads;
        if(resize) ++pitch;
        return data;
    }
};

int main() {
    using namespace shinki::krkr;
    Texture texture;
    std::array<std::uint8_t, 12> output{};
    const auto info = frame_geometry(texture, 2, 4);
    auto stale = info;
    ++stale.width;
    try {
        copy_texture(texture, stale, info, output.data(), output.size());
        return 1;
    } catch(const std::runtime_error &) {}
    if(texture.reads) return 2;
    copy_texture(texture, info, info, output.data(), output.size());
    const decltype(output) expected{1,2,3,4,0,0,5,6,7,8,0,0};
    if(output != expected || texture.reads != 1) return 3;
    texture.resize = true;
    output.fill(42);
    try {
        copy_texture(texture, info, info, output.data(), output.size());
        return 4;
    } catch(const std::runtime_error &) {}
    for(auto byte : output) if(byte != 42) return 5;
    texture.pitch = 3;
    try {
        frame_geometry(texture, 2, 4);
        return 6;
    } catch(const std::runtime_error &) {}
    return 0;
}
