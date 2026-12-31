#include "shinki_emu.h"
#include <atomic>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>

extern "C" ShinkiEmuStatus shinki_emu_query(uint32_t, const ShinkiEmuCoreApi **) noexcept;

namespace {
ShinkiEmuBytes bytes(std::string_view text) {
    return {reinterpret_cast<const uint8_t *>(text.data()), text.size()};
}

void checked(ShinkiEmuStatus status, const ShinkiEmuError &error = {}) {
    if(status != ShinkiEmuOK)
        throw std::runtime_error("KrKr2 status " + std::to_string(status) + ": " +
            std::string(reinterpret_cast<const char *>(error.message), error.message_len));
}

struct Trace {
    std::mutex mutex;
    std::condition_variable ready;
    std::string events;
    unsigned marks = 0, observed = 0;

    static ShinkiEmuStatus request(void *context, const ShinkiEmuWindowRequest *request,
                                  ShinkiEmuWindowResult *, ShinkiEmuError *) {
        if(request->kind != ShinkiEmuWINDOW_TITLE) return ShinkiEmuUNSUPPORTED;
        const std::string_view title(reinterpret_cast<const char *>(request->text.data), request->text.len);
        if(title.substr(0, 6) != "input:") return ShinkiEmuOK;
        const auto event = title.substr(title.find(':', 6) + 1);
        auto &trace = *static_cast<Trace *>(context);
        std::lock_guard<std::mutex> lock(trace.mutex);
        if(event == "mark") {
            ++trace.marks;
            trace.ready.notify_one();
        } else {
            trace.events.append(event);
            trace.events += '\n';
        }
        return ShinkiEmuOK;
    }

    void expect(std::string_view expected) {
        std::unique_lock<std::mutex> lock(mutex);
        if(!ready.wait_for(lock, std::chrono::seconds(2), [&] { return marks > observed; }))
            throw std::runtime_error("Timed out waiting for ordered window input; received:\n" + events);
        ++observed;
        if(events != expected)
            throw std::runtime_error("Expected:\n" + std::string(expected) + "Received:\n" + events);
        events.clear();
    }
};

void exercise(const std::filesystem::path &fixture) {
    const ShinkiEmuCoreApi *api = nullptr;
    checked(shinki_emu_query(ShinkiEmuABI_VERSION, &api));
    if (!api || api->header.size < sizeof(*api) || api->header.version != ShinkiEmuABI_VERSION || api->layout != ShinkiEmuCORE_LAYOUT)
        throw std::runtime_error("ABI layout mismatch");
    const ShinkiEmuCoreApi *legacy = api;
    if (shinki_emu_query(3, &legacy) != ShinkiEmuUNSUPPORTED || legacy)
        throw std::runtime_error("Legacy ABI must be rejected");
    const void *extension = nullptr;
    checked(api->extension(bytes("shinki.emu.input_pointer_cancel"), 1, &extension));
    const auto header = static_cast<const ShinkiEmuHeader *>(extension);
    if(!header || header->size < sizeof(*header) || header->version != ShinkiEmuABI_VERSION)
        throw std::runtime_error("Invalid pointer cancellation extension");

    Trace trace;
    const auto game = std::filesystem::absolute(fixture).u8string();
    checked(api->extension(bytes("shinki.emu.audio_output"), 1, &extension));
    const auto audioHeader = static_cast<const ShinkiEmuHeader *>(extension);
    if(!audioHeader || audioHeader->size < sizeof(*audioHeader) || audioHeader->version != 1)
        throw std::runtime_error("Invalid host audio marker");

    // Headless tests still mix PCM and advance the playback clock.
    std::atomic<uint64_t> played{0};
    ShinkiEmuAudioOutputV1 audioSink{
        {sizeof(audioSink), 1}, &played,
        [](void *p, const float *pcm, size_t frames) -> ShinkiEmuStatus {
            for(size_t i = 0; i < 2 * frames; ++i)
                if(!std::isfinite(pcm[i])) return ShinkiEmuCORE_ERROR;
            static_cast<std::atomic<uint64_t> *>(p)->fetch_add(frames);
            return ShinkiEmuOK;
        },
        [](void *) -> ShinkiEmuStatus { return ShinkiEmuOK; },
        [](void *p, ShinkiEmuAudioProgressV1 *out) -> ShinkiEmuStatus {
            const auto frames = static_cast<std::atomic<uint64_t> *>(p)->load();
            *out = {frames, frames};
            return ShinkiEmuOK;
        },
        [](void *) {}
    };
    const ShinkiEmuServiceEntry audio{bytes("shinki.emu.audio_output"), 1, sizeof(audioSink), &audioSink};
    ShinkiEmuOpenRequest request{};
    request.services = &audio;
    request.service_count = 1;
    request.header = {sizeof(request), ShinkiEmuABI_VERSION};
    request.game_path = bytes(game);
    request.session_epoch = 1;
    request.window = {64, 64, 1, 1, 0};
    request.host.header = {sizeof(request.host), ShinkiEmuABI_VERSION};
    request.host.window = {&trace, Trace::request, [](void *, uint64_t, uint64_t) {}};
    request.host.cancellation = {nullptr, [](void *, uint64_t) -> uint32_t { return 0; }};
    ShinkiEmuError error{};
    const ShinkiEmuDiagnostics diagnostics{{sizeof(diagnostics), ShinkiEmuABI_VERSION}, nullptr,
        [](void *, const ShinkiEmuLogRecord *log) {
            if(log->level <= ShinkiEmuLOG_WARN && log->message.len)
                std::cerr << std::string_view(reinterpret_cast<const char *>(log->message.data), log->message.len) << '\n';
        }, nullptr};
    checked(api->extension(bytes("shinki.emu.diagnostics"), 1, &extension));
    const auto sink = static_cast<const ShinkiEmuDiagnosticsSinkV1 *>(extension);
    if (!sink || sink->header.version != 1 || sink->header.size < sizeof(*sink) || !sink->initialize)
        throw std::runtime_error("Invalid diagnostics extension");
    checked(sink->initialize(&diagnostics, &error), error);
    ShinkiEmuOpenResult opened{};
    checked(api->open(&request, &opened, &error), error);
    const auto close = [api](void *session) { api->close(session, nullptr); };
    std::unique_ptr<void, decltype(close)> session(opened.session, close);
    ShinkiEmuFrameSurface frame{};
    checked(api->extension(bytes("shinki.emu.cpu_frame"), 1, &extension));
    const auto video = static_cast<const ShinkiEmuCpuFrameV1 *>(extension);
    if (!video || video->header.version != 1 || video->header.size < sizeof(*video) || !video->frame)
        throw std::runtime_error("Invalid frame extension");
    checked(video->frame(session.get(), {}, &frame, &error), error);
    if(frame.state != ShinkiEmuFRAME_READY || !frame.cpu.release)
        throw std::runtime_error("Fixture did not present a frame");
    const std::unique_ptr<void, decltype(frame.cpu.release)> lease(frame.cpu.owner, frame.cpu.release);

    const auto send = [&](const ShinkiEmuInputEvent &event) {
        checked(api->input(session.get(), &event, 1, &error), error);
    };
    const auto pointer = [&](uint32_t kind, uint32_t button, bool pressed, double xy, ShinkiEmuFrameIdentity displayed) {
        ShinkiEmuInputEvent event{};
        event.kind = kind;
        event.button = button;
        event.pressed = pressed;
        event.x = xy * frame.info.raster.width / frame.info.logical.width;
        event.y = xy * frame.info.raster.height / frame.info.logical.height;
        event.displayed = displayed;
        send(event);
    };
    const auto primary = [&](bool pressed, double xy) {
        pointer(ShinkiEmuINPUT_POINTER_BUTTON, ShinkiEmuBUTTON_PRIMARY, pressed, xy, frame.identity);
    };
    const auto mark = [&](double xy, std::string_view expected) {
        // A middle-button MouseUp is an ordered marker through the same VM queue.
        for(const bool pressed : {true, false})
            pointer(ShinkiEmuINPUT_POINTER_BUTTON, ShinkiEmuBUTTON_MIDDLE, pressed, xy, frame.identity);
        trace.expect(expected);
    };
    const auto key = [&](bool pressed) {
        ShinkiEmuInputEvent event{};
        event.kind = ShinkiEmuINPUT_KEY;
        event.physical_key = bytes("KeyA");
        event.pressed = pressed;
        send(event);
    };

    primary(true, 4);
    primary(false, 6);
    mark(6, "down:4,4\nclick:6,6\nup:6,6\n");

    key(true);
    primary(true, 4);
    pointer(ShinkiEmuINPUT_POINTER_CANCEL, ShinkiEmuBUTTON_PRIMARY, false, 8, frame.identity);
    // No focus or window event precedes this marker. Repeated and late ends
    // must not enqueue a second MouseUp (or a Click).
    pointer(ShinkiEmuINPUT_POINTER_CANCEL, ShinkiEmuBUTTON_PRIMARY, false, 10, frame.identity);
    primary(false, 10);
    mark(10, "down:4,4\nup:8,8\n");
    key(false);
    mark(10, "key-up\n");

    auto stale_frame = frame.identity;
    stale_frame.generation = UINT64_MAX;
    for(const auto unavailable_frame : {ShinkiEmuFrameIdentity{}, stale_frame}) {
        primary(true, 4);
        pointer(ShinkiEmuINPUT_POINTER_CANCEL, ShinkiEmuBUTTON_PRIMARY, false, 8, unavailable_frame);
        mark(4, "down:4,4\nup:4,4\n");
    }

    enum class Cleanup { Focus, Suspend };
    for(const auto reason : {Cleanup::Focus, Cleanup::Suspend}) {
        key(true);
        primary(true, 4);
        mark(4, "down:4,4\n");
        {
            ShinkiEmuInputEvent window{};
            window.kind = ShinkiEmuINPUT_WINDOW;
            window.window = request.window;
            window.window.focused = reason != Cleanup::Focus;
            window.window.suspended = reason == Cleanup::Suspend;
            send(window);
            window.window = request.window;
            send(window);
        }
        mark(4, "key-up\nup:4,4\n");
        key(false);
        primary(false, 4);
        mark(4, "");
    }

    primary(true, 4);
    primary(false, 4);
    mark(4, "down:4,4\nclick:4,4\nup:4,4\n");
    checked(api->close(session.release(), &error), error);
    if(!played.load()) throw std::runtime_error("Host audio clock never advanced");
}
}

int main(int argc, char **argv) {
    try {
        if(argc != 2) throw std::runtime_error("usage: shinki_emu_krkr2_input_test <fixture directory>");
        exercise(std::filesystem::u8path(argv[1]));
    } catch(const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
