#pragma once

#include "shinki_emu.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace shinki::krkr {
inline constexpr std::string_view audio_name = "shinki.emu.audio_output";

// Only the owner thread mixes and submits PCM. The immutable service copy
// lets close interrupt a blocked host write before it joins the owner.
class NativeAudio {
    ShinkiEmuAudioOutputV1 output_{};
    std::uint64_t remainder_ = 0;
    std::array<float, 2 * 960> pcm_{};
    bool pending_ = false;

public:
    ShinkiEmuStatus bind(const ShinkiEmuOpenRequest &request) {
        if(request.service_count && (!request.services ||
           reinterpret_cast<uintptr_t>(request.services) % alignof(ShinkiEmuServiceEntry)))
            return ShinkiEmuINVALID_ARGUMENT;
        ShinkiEmuAudioOutputV1 result{};
        for(size_t i = 0; i < request.service_count; ++i) {
            const auto &entry = request.services[i];
            if(entry.name.len && !entry.name.data) return ShinkiEmuINVALID_ARGUMENT;
            if(entry.version != ShinkiEmuAUDIO_OUTPUT_VERSION || entry.name.len != audio_name.size() ||
               std::string_view(reinterpret_cast<const char *>(entry.name.data), entry.name.len) != audio_name)
                continue;
            if(result.context || !entry.table || entry.size < sizeof(result) ||
               reinterpret_cast<uintptr_t>(entry.table) % alignof(ShinkiEmuAudioOutputV1))
                return ShinkiEmuINVALID_ARGUMENT;
            const auto *service = static_cast<const ShinkiEmuAudioOutputV1 *>(entry.table);
            if(service->header.version != entry.version || service->header.size < sizeof(result) ||
               !service->context || !service->write || !service->flush || !service->progress || !service->cancel)
                return ShinkiEmuINVALID_ARGUMENT;
            result = *service;
        }
        output_ = result;
        return ShinkiEmuOK;
    }

    bool enabled() const { return output_.context != nullptr; }
    void cancel() const noexcept {
        if(enabled()) output_.cancel(output_.context);
    }
    ShinkiEmuStatus flush() {
        if(!pending_) return ShinkiEmuOK;
        const auto status = output_.flush(output_.context);
        if(status == ShinkiEmuOK) pending_ = false;
        return status;
    }

    ShinkiEmuStatus submit(const float *pcm, std::size_t frames) {
        if(!enabled() || !frames) return ShinkiEmuOK;
        const auto status = output_.write(output_.context, pcm, frames);
        if(status == ShinkiEmuOK) pending_ = true;
        return status;
    }

    template<class Mix>
    ShinkiEmuStatus advance(std::uint64_t elapsed_ns, Mix mix) {
        if(!enabled()) return ShinkiEmuOK;
        // Carry sub-frame time across ticks. Bound catch-up after suspension.
        constexpr std::uint64_t second = 1000000000;
        const auto scaled = std::min(elapsed_ns, second / 4) * 48000 + remainder_;
        remainder_ = scaled % second;
        auto frames = scaled / second;
        while(frames) {
            const auto count = std::min<std::uint64_t>(frames, pcm_.size() / 2);
            std::fill_n(pcm_.data(), count * 2, 0.0f);
            mix(pcm_.data(), static_cast<int>(count));
            const auto status = output_.write(output_.context, pcm_.data(), count);
            if(status != ShinkiEmuOK) return status;
            pending_ = true;
            frames -= count;
        }
        return ShinkiEmuOK;
    }
};
} // namespace shinki::krkr
