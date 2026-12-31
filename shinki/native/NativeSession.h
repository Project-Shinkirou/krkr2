#pragma once
#include "NativeOwner.h"
#include "NativeInput.h"
#include <memory>
#include <thread>

namespace shinki::krkr {
class NativeAudio;
class NativeSession final {
    struct State;
    const std::thread::id thread_ = std::this_thread::get_id();
    std::unique_ptr<State> state_;
    NativeInput input_;
public:
    void check_thread() const;
    explicit NativeSession(const ShinkiKrkrBootOptions &);
    ~NativeSession();
    void boot(const ShinkiKrkrBootOptions &, NativeAudio &);
    std::uint64_t frame_interval_ns() const { return 16666667; }
    std::uint64_t modal_wait_ns() const { return 0; }
    ShinkiKrkrFrameInfo frame_info() const;
    void copy_frame(const ShinkiKrkrFrameInfo &, std::uint8_t *, std::uint64_t);
    ShinkiKrkrAdvanceResult advance(std::uint64_t, const ShinkiKrkrEvent *, std::uint32_t);
    void shutdown();
};
}
