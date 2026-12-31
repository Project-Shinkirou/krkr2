#pragma once
#include "NativeFrame.h"
#if KRKR2_ENABLE_SDL3_HOST
#include "SdlGpu.h"
#endif

namespace shinki::krkr {
class NativePresentation {
#if KRKR2_ENABLE_SDL3_HOST
    PendingFrame<::krkr::sdl::gpu::HybridTexture, ::krkr::sdl::gpu::Texture> pending_;
#endif
public:
    template<class Texture>
    void submit([[maybe_unused]] Texture *source) {
#if KRKR2_ENABLE_SDL3_HOST
        pending_.submit(source);
#endif
    }
    template<class Texture>
    Texture *get(Texture *source) const {
#if KRKR2_ENABLE_SDL3_HOST
        if(auto *snapshot = pending_.get()) return snapshot;
#endif
        return source;
    }
    template<class Texture>
    void copy(Texture *source, const ShinkiKrkrFrameInfo &expected,
              const ShinkiKrkrFrameInfo &actual, std::uint8_t *target, std::uint64_t bytes) {
#if KRKR2_ENABLE_SDL3_HOST
        copy_prepared_texture(*get(source), expected, actual, target, bytes,
                              [this] { pending_.download(); });
#else
        copy_texture(*source, expected, actual, target, bytes);
#endif
    }
    void reset() {
#if KRKR2_ENABLE_SDL3_HOST
        pending_.reset();
#endif
    }
};
}
