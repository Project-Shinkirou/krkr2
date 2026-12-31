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

struct Snapshot : Texture {
    int serial = 0, downloads = 0;
    bool fail = false;
    bool DownloadFrame() { ++downloads; return !fail; }
};
struct Source { virtual ~Source() = default; };
struct Hybrid : Source {
    int serial = 0;
    bool SnapshotFrame(std::unique_ptr<Snapshot> &snapshot) {
        if(!serial) return false;
        if(!snapshot) snapshot = std::make_unique<Snapshot>();
        snapshot->serial = serial;
        return true;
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
    PendingFrame<Hybrid, Snapshot> pending;
    Hybrid hybrid;
    Source *source = &hybrid;
    hybrid.serial = 1;
    pending.submit(source);
    hybrid.serial = 2;
    pending.submit(source);
    auto *frame = pending.get();
    if(!frame || frame->serial != 2 || frame->downloads) return 7;
    const auto copy = [&](const auto &lease) {
        copy_prepared_texture(*frame, lease, info, output.data(), output.size(),
                              [&] { pending.download(); });
    };
    try { copy(stale); return 8; } catch(const std::runtime_error &) {}
    if(frame->downloads) return 9;
    frame->fail = true;
    try { copy(info); return 10; } catch(const std::runtime_error &) {}
    if(frame->reads) return 11;
    frame->fail = false;
    copy(info);
    copy(info);
    if(frame->downloads != 2 || output != expected) return 12;
    hybrid.serial = 3;
    pending.submit(source);
    hybrid.serial = 0;
    pending.submit(source);
    pending.download();
    if(pending.get() || frame->downloads != 2) return 13;
    pending.reset();
    if(pending.get()) return 14;
    return 0;
}
