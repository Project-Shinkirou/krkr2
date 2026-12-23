#pragma once
#include "NativeOwner.h"
#include <cstring>
#include <memory>
#include <stdexcept>

namespace shinki::krkr {
// Follow the upstream headless host's deferred GPU snapshot protocol.
// A CPU-authored submission supersedes any pending GPU frame.
template<class Hybrid, class Snapshot>
class PendingFrame {
    std::unique_ptr<Snapshot> snapshot_;
    bool active_ = false, pending_ = false;
public:
    template<class Texture>
    void submit(Texture *source) {
        active_ = pending_ = false;
        if(auto *hybrid = dynamic_cast<Hybrid *>(source))
            active_ = pending_ = hybrid->SnapshotFrame(snapshot_);
    }
    Snapshot *get() const { return active_ ? snapshot_.get() : nullptr; }
    void download() {
        if(!pending_) return;
        if(!snapshot_->DownloadFrame())
            throw std::runtime_error("SHINKI_EMU_KRKR_NATIVE_FRAME_READBACK");
        pending_ = false;
    }
    void reset() {
        active_ = pending_ = false;
        snapshot_.reset();
    }
};

// Querying geometry must not force an SDL GPU download. Read the CPU mirror
// only after the owner has supplied a matching writable frame lease.
template<class Texture>
ShinkiKrkrFrameInfo frame_geometry(Texture &texture, unsigned logical_width, unsigned logical_height) {
    const auto pitch = texture.GetPitch();
    ShinkiKrkrFrameInfo result{texture.GetWidth(), texture.GetHeight(), logical_width, logical_height,
        pitch > 0 ? static_cast<std::uint32_t>(pitch) : 0};
    if(!result.width || !result.height || !result.logical_width || !result.logical_height ||
       static_cast<std::uint64_t>(result.width) * 4 > result.stride ||
       static_cast<std::uint64_t>(result.stride) * result.height > 67108864 ||
       static_cast<std::uint64_t>(result.width) * result.logical_height !=
       static_cast<std::uint64_t>(result.height) * result.logical_width)
        throw std::runtime_error("SHINKI_EMU_KRKR_NATIVE_FRAME_GEOMETRY");
    return result;
}

template<class Texture, class Prepare>
void copy_prepared_texture(Texture &texture, const ShinkiKrkrFrameInfo &expected,
                  const ShinkiKrkrFrameInfo &actual, std::uint8_t *target, std::uint64_t bytes, Prepare prepare) {
    if(expected.width != actual.width || expected.height != actual.height ||
       expected.logical_width != actual.logical_width || expected.logical_height != actual.logical_height ||
       expected.stride != actual.stride || !target ||
       bytes != static_cast<std::uint64_t>(actual.stride) * actual.height)
        throw std::runtime_error("SHINKI_EMU_KRKR_NATIVE_FRAME_TARGET");
    prepare();
    const auto source = static_cast<const std::uint8_t *>(texture.GetPixelData());
    if(!source || texture.GetPitch() != actual.stride)
        throw std::runtime_error("SHINKI_EMU_KRKR_NATIVE_FRAME_READBACK");
    // Do not copy uninitialized or off-canvas native padding into a CPU lease.
    // Preserve the original stride, writing visible bytes once and clearing padding.
    const auto row_bytes = static_cast<std::size_t>(actual.width) * 4;
    for(unsigned int row = 0; row < actual.height; ++row) {
        const auto offset = static_cast<std::size_t>(row) * actual.stride;
        std::memcpy(target + offset, source + offset, row_bytes);
        std::memset(target + offset + row_bytes, 0, actual.stride - row_bytes);
    }
}

template<class Texture>
void copy_texture(Texture &texture, const ShinkiKrkrFrameInfo &expected,
                  const ShinkiKrkrFrameInfo &actual, std::uint8_t *target, std::uint64_t bytes) {
    copy_prepared_texture(texture, expected, actual, target, bytes, [] {});
}
}
