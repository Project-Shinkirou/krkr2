// Standalone regression. No device, VM or platform audio libraries are used.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "NativeAudio.h"
#include <cassert>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

using shinki::krkr::NativeAudio;
using shinki::krkr::audio_name;

struct Sink {
    std::mutex mutex;
    std::condition_variable wake;
    bool block = false, waiting = false, stopped = false;
    size_t frames = 0, flushes = 0;
    static ShinkiEmuStatus write(void *context, const float *data, size_t n) {
        auto &sink = *static_cast<Sink *>(context);
        assert(n > 0 && n <= 960);
        for(size_t i = 0; i < n; ++i) {
            assert(data[2*i] == 0.5f && data[2*i+1] == -0.5f);
        }
        std::unique_lock<std::mutex> lock(sink.mutex);
        sink.waiting = true;
        sink.wake.notify_all();
        sink.wake.wait(lock, [&] { return !sink.block || sink.stopped; });
        if(sink.stopped) return ShinkiEmuCANCELLED;
        sink.frames += n;
        return ShinkiEmuOK;
    }
    static ShinkiEmuStatus flush(void *p) {
        ++static_cast<Sink *>(p)->flushes;
        return ShinkiEmuOK;
    }
    static ShinkiEmuStatus progress(void *, ShinkiEmuAudioProgressV1 *) {
        return ShinkiEmuOK;
    }
    static void cancel(void *p) {
        auto &sink = *static_cast<Sink *>(p);
        std::lock_guard<std::mutex> lock(sink.mutex);
        sink.stopped = true;
        sink.wake.notify_all();
    }
};

static void mix(float *pcm, int n) {
    for(int i = 0; i < n; ++i) {
        assert(pcm[2*i] == 0 && pcm[2*i+1] == 0);
        pcm[2*i] = 0.5f;
        pcm[2*i+1] = -0.5f;
    }
}

int main() {
    Sink sink;
    NativeAudio audio;
    ShinkiEmuOpenRequest request{};
    ShinkiEmuAudioOutputV1 service{{sizeof(service), 1}, &sink, Sink::write,
                                  Sink::flush, Sink::progress, Sink::cancel};
    ShinkiEmuServiceEntry entry{
        {reinterpret_cast<const uint8_t *>(audio_name.data()), audio_name.size()},
        1, sizeof(service), &service};
    assert(audio.bind(request) == ShinkiEmuOK && !audio.enabled());
    request.service_count = 1;
    assert(audio.bind(request) == ShinkiEmuINVALID_ARGUMENT);
    request.services = &entry;
    entry.size--;
    assert(audio.bind(request) == ShinkiEmuINVALID_ARGUMENT);
    entry.size++;
    service.cancel = nullptr;
    assert(audio.bind(request) == ShinkiEmuINVALID_ARGUMENT);
    service.cancel = Sink::cancel;
    const ShinkiEmuServiceEntry duplicate[]{entry, entry};
    request.services = duplicate;
    request.service_count = 2;
    assert(audio.bind(request) == ShinkiEmuINVALID_ARGUMENT);
    request.service_count = 1;
    assert(audio.bind(request) == ShinkiEmuOK && audio.enabled());
    service = {};
    float block[960 * 2]{};
    mix(block, 960);
    assert(audio.submit(block, 0) == ShinkiEmuOK && sink.frames == 0);
    assert(audio.submit(block, 960) == ShinkiEmuOK && sink.frames == 960);
    assert(audio.flush() == ShinkiEmuOK && sink.flushes == 1);
    sink.frames = sink.flushes = 0;
    for(int i = 0; i < 60; ++i)
        assert(audio.advance(16666666 + (i % 3 != 0), mix) == ShinkiEmuOK);
    assert(sink.frames == 48000);
    assert(audio.advance(UINT64_MAX, mix) == ShinkiEmuOK && sink.frames == 60000);
    assert(audio.flush() == ShinkiEmuOK && audio.flush() == ShinkiEmuOK && sink.flushes == 1);
    sink.waiting = false;
    sink.block = true;
    std::thread owner([&] {
        assert(audio.advance(10000000, mix) == ShinkiEmuCANCELLED);
    });
    {
        std::unique_lock<std::mutex> lock(sink.mutex);
        sink.wake.wait(lock, [&]{ return sink.waiting; });
    }
    audio.cancel();
    owner.join();
}
