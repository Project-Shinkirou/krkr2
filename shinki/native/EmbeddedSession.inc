// Compiled in HeadlessHost.cpp so the upstream GPU window and pump remain
// private. No SDL main loop, stdin channel or second presentation engine.
#include "NativeSession.h"
#include "EmbeddedExit.h"
#include "NativeAudio.h"
#include "HostModal.h"
#include "services/LocalHostServices.h"
#include "InputState.h"
#include "InputModifiers.h"
#include <boost/locale/encoding_utf.hpp>

void TVPSetVirtualPcmSink(void (*)(void *, const float *, unsigned), void *);

namespace {
using EmbeddedHost = krkr::headless::Session;
thread_local EmbeddedHost *embedded = nullptr;
thread_local ShinkiKrkrCallbacks callbacks{};
thread_local shinki::krkr::HostModal *hostModal = nullptr;
tTJSNI_Window *targetWindow() {
    auto *window = embedded ? embedded->Target() : nullptr;
    return window ? window->native : nullptr;
}
void postKey(unsigned code, bool down) {
    auto *window = targetWindow();
    if(!window) return;
    auto &state = krkr::input::sharedState();
    if(down) {
        state.press(code);
        TVPPostInputEvent(new tTVPOnKeyDownInputEvent(window, code, 0));
    } else {
        state.release(code);
        TVPPostInputEvent(new tTVPOnKeyUpInputEvent(window, code, 0));
    }
}
void postMove(float x, float y) {
    embedded->ops.pointer(x, y);
    if(auto *window = targetWindow())
        TVPPostInputEvent(new tTVPOnMouseMoveInputEvent(window, x, y, 0));
}
void postButton(int index, bool down, float x, float y, bool cancel) {
    auto *window = targetWindow();
    if(!window) return;
    embedded->ops.pointer(x, y);
    auto button = static_cast<tTVPMouseButton>(index);
    auto &state = krkr::input::sharedState();
    const auto key = button == mbLeft ? krkr::input::key::leftMouse :
        button == mbRight ? krkr::input::key::rightMouse :
        krkr::input::key::middleMouse;
    if(down) {
        if(button == mbLeft || button == mbRight || button == mbMiddle) state.press(key);
        TVPPostInputEvent(new tTVPOnMouseDownInputEvent(window, x, y, button, 0));
    } else {
        if(button == mbLeft || button == mbRight || button == mbMiddle) state.release(key);
        if(!cancel && button == mbLeft)
            TVPPostInputEvent(new tTVPOnClickInputEvent(window, x, y));
        TVPPostInputEvent(new tTVPOnMouseUpInputEvent(window, x, y, button, 0, cancel));
    }
}
void postWheel(int delta, float x, float y) {
    if(auto *window = targetWindow())
        TVPPostInputEvent(new tTVPOnMouseWheelInputEvent(window, 0, delta, x, y));
}
void postText(const std::string &text) {
    if(auto *window = targetWindow())
        for(auto unit : boost::locale::conv::utf_to_utf<char16_t>(text))
            TVPPostInputEvent(new tTVPOnKeyPressInputEvent(window, unit));
}
void postClose() {
    if(auto *window = embedded->Target()) window->Close();
}
void sinkPcm(void *context, const float *samples, unsigned frames) {
    auto *audio = static_cast<shinki::krkr::NativeAudio *>(context);
    if(audio->submit(samples, frames) != ShinkiEmuOK &&
       !(callbacks.is_cancelled && callbacks.is_cancelled(callbacks.context)))
        throw std::runtime_error("KRKR_AUDIO_WRITE");
}
}

bool TVPEmbeddedMessage(const ttstr &text, const ttstr &caption,
                        const std::vector<ttstr> &buttons, int &result) {
    if(!hostModal) return false;
    std::vector<std::string> labels;
    for(const auto &button : buttons) labels.push_back(button.AsU8String());
    result = hostModal->show(caption.AsU8String(), text.AsU8String(), labels);
    return true;
}

bool TVPRequestEmbeddedExit(int code) {
    if(!shinki::krkr::EmbeddedExit::request(code)) return false;
    if(embedded) embedded->RequestQuit(code);
    return true;
}

namespace shinki::krkr {
struct NativeSession::State {
    EmbeddedExit exit;
    EmbeddedHost host;
    HostModal modal;
    ::krkr::host::LocalServices services;
    ::krkr::settings::ScopedSettings settings;
    bool focused, visible;
    std::uint64_t fraction = 0;
    explicit State(const ShinkiKrkrBootOptions &o) :
        modal(o.callbacks.context, o.callbacks.modal),
        services(std::string(reinterpret_cast<const char *>(o.writable_root_utf8),
                             o.writable_root_bytes)),
        settings([&o] {
            auto config = std::make_shared<::krkr::settings::Settings>();
            config->run.headless = config->run.virtualClock = true;
            const std::string root(reinterpret_cast<const char *>(o.resource_root_utf8),
                                   o.resource_root_bytes);
            const auto font = std::filesystem::u8path(root) / "NotoSansCJK-Regular.ttc";
            if(std::filesystem::is_regular_file(font))
                config->font.defaultFont = font.generic_u8string();
            return config;
        }()), focused(o.window.focused), visible(o.window.visible) {}
};

NativeSession::NativeSession(const ShinkiKrkrBootOptions &) :
    input_({postKey, postMove, postButton, postWheel, postText, [](bool){}, postClose}) {}
NativeSession::~NativeSession() {
    try { shutdown(); } catch(...) {}
}
std::uint64_t NativeSession::modal_wait_ns() const {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        state_->modal.owner_waiting()).count();
}
void NativeSession::check_thread() const {
    if(thread_ != std::this_thread::get_id()) throw std::logic_error("KRKR_THREAD");
}
void NativeSession::boot(const ShinkiKrkrBootOptions &o, NativeAudio &audio) {
    check_thread();
    if(::krkr::headless::Active()) throw std::logic_error("KRKR_BUSY");
    state_ = std::make_unique<State>(o);
    auto &host = state_->host;
    TVPMainThreadID = std::this_thread::get_id();
    TVPRedirectLogsToStderr();
    TVPInitLogging();
    TVPSetModalDialogsSuppressed(true);
    ::krkr::headless::session = embedded = &host;
    callbacks = o.callbacks;
    hostModal = &state_->modal;
    ::krkr::headless::onCaption = [](const std::string &text) {
        if(callbacks.caption) callbacks.caption(callbacks.context, text);
    };
    ::krkr::render::RequireGpuBackend();
    ::krkr::determinism::Enable(0);
    TJS::TJSSetRandomSeed(0);
    ::krkr::virtualclock::Enable(0);
    TVPSetVirtualPcmSink(sinkPcm, &audio);
    TVPUseNullAudioRenderer();
    ::krkr::i18n::SetLanguage(TVPGetCurrentLanguage());
    const std::string game(reinterpret_cast<const char *>(o.game_path_utf8),
                           o.game_path_bytes);
    Application->StartApplication(ttstr(game));
    if(!host.Live()) throw std::runtime_error("KRKR_NO_WINDOW");
    if(state_->visible && state_->focused) TVPOnHostForeground();
    for(int i=0; i<60 && !host.ending && host.Target() &&
        !host.Target()->Frame().Valid(); ++i) {
        if(o.callbacks.is_cancelled && o.callbacks.is_cancelled(o.callbacks.context))
            throw NativeCancelled();
        host.PumpFrame();
    }
    frame_info();
}
ShinkiKrkrFrameInfo NativeSession::frame_info() const {
    check_thread();
    auto *window = state_->host.Target();
    if(!window || !window->Frame().Valid()) throw std::runtime_error("KRKR_NO_FRAME");
    const auto &f = window->Frame();
    return {f.width, f.height, static_cast<unsigned>(window->GetWidth()),
            static_cast<unsigned>(window->GetHeight()), f.width * 4};
}
void NativeSession::copy_frame(const ShinkiKrkrFrameInfo &info, std::uint8_t *dst,
                               std::uint64_t bytes) {
    check_thread();
    const auto &frame = state_->host.Target()->Frame();
    if(!dst || info.width != frame.width || info.height != frame.height ||
       bytes != frame.rgba.size()) throw std::runtime_error("KRKR_FRAME_SIZE");
    std::memcpy(dst, frame.rgba.data(), frame.rgba.size());
}
ShinkiKrkrAdvanceResult NativeSession::advance(std::uint64_t elapsed,
        const ShinkiKrkrEvent *events, std::uint32_t count) {
    check_thread();
    auto &s = *state_;
    if(auto end = s.exit.result(); end.state) return end;
    bool reset = false;
    for(std::uint32_t i=0; i<count && !s.host.ending; ++i) {
        const auto &event = events[i];
        bool active = s.focused && s.visible;
        input_.apply(event);
        if(event.kind == 6) s.focused = event.value;
        if(event.kind == 8) s.visible = event.value;
        if(active != (s.focused && s.visible)) {
            reset = true;
            if(active) TVPOnHostBackground();
            else TVPOnHostForeground();
        }
    }
    if(!s.host.ending && s.focused && s.visible && !reset) {
        s.fraction += std::min<std::uint64_t>(elapsed, 250000000);
        unsigned ms = static_cast<unsigned>(s.fraction / 1000000);
        s.fraction %= 1000000;
        while(ms && !s.host.ending) {
            const auto step = std::min(ms, 20u);
            s.host.PumpFrame(step);
            if(auto end = s.exit.result(); end.state) return end;
            ms -= step;
        }
    }
    if(s.host.ending || !s.host.Target()) return {2, s.host.exitCode, 0, 0};
    return {0, 0, reset, s.focused && s.visible && s.host.Target()->Frame().Valid()};
}
void NativeSession::shutdown() {
    check_thread();
    if(!state_) return;
    auto cleanup = std::move(state_);
    TVPSetVirtualPcmSink(nullptr, nullptr);
    ::krkr::headless::onCaption = nullptr;
    callbacks = {};
    hostModal = nullptr;
    try {
        input_.release();
        if(cleanup->focused && cleanup->visible) TVPOnHostBackground();
        Application->StopImageLoader();
        TVPSystemUninit();
    } catch(...) {
        ::krkr::headless::session = embedded = nullptr;
        throw;
    }
    ::krkr::headless::session = embedded = nullptr;
    cleanup.reset();
#if KRKR2_ENABLE_SDL3_HOST
    ::krkr::sdl::gpu::ResetSharedDevice();
#endif
}
}
