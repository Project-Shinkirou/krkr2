#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include "NativeText.h"
#include "shinki_emu.h"
#ifdef SHINKI_SHARED_CPU_POOL
#include <shinki_cpu_pool.hpp>
#endif
#include "NativeSession.h"
#include "NativeLifecycle.h"
#include "NativeAudio.h"
#include "NativeLog.h"
#ifdef __ANDROID__
#include "AndroidHost.h"
#endif
#include <spdlog/spdlog.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

extern void TVPInstallHostAudioRenderer();
extern void TVPMixHostAudio(float *, int);

namespace {
#if defined(SHINKI_EMU_STATIC_CORE) && defined(__ANDROID__)
std::string static_resources;
std::mutex static_resources_mutex;
#endif
using Clock = std::chrono::steady_clock;
std::atomic<bool> runtime_poisoned{false};
template<size_t N> ShinkiEmuBytes literal(const char (&s)[N]) { return {reinterpret_cast<const uint8_t *>(s), N - 1}; }
struct Failure : std::runtime_error {
    ShinkiEmuStatus status;
    ShinkiEmuError detail{};
    bool has_detail = false;
    Failure(ShinkiEmuStatus s, const char *message) : std::runtime_error(message), status(s) {}
    Failure(ShinkiEmuStatus s, const ShinkiEmuError &error)
        : std::runtime_error(std::string(reinterpret_cast<const char *>(error.message),
              std::min<size_t>(error.message_len, sizeof(error.message)))),
          status(s), detail(error), has_detail(true) {}
};
void require(bool condition, const char *code, ShinkiEmuStatus status = ShinkiEmuINVALID_ARGUMENT) {
    if(!condition) throw Failure(status, code);
}
void error(ShinkiEmuError *out, const char *message) noexcept {
    if(!out) return;
    *out = {};
    const auto n = std::min(std::strlen(message), sizeof(out->message));
    std::memcpy(out->message, message, n); out->message_len = static_cast<uint32_t>(n);
    constexpr char code[] = "KRKR_NATIVE";
    std::memcpy(out->code, code, sizeof(code) - 1); out->code_len = sizeof(code) - 1;
}
template<class F> ShinkiEmuStatus boundary(ShinkiEmuError *out, F call) noexcept {
    if(out) *out = {};
    try { call(); return ShinkiEmuOK; }
    catch(const NativeCancelled &e) { error(out, e.what()); return ShinkiEmuCANCELLED; }
    catch(const Failure &e) {
        if(out && e.has_detail) *out = e.detail; else error(out, e.what());
        return e.status;
    }
    catch(const std::exception &e) { error(out, e.what()); return ShinkiEmuCORE_ERROR; }
    catch(...) { error(out, "KRKR_NATIVE_EXCEPTION"); return ShinkiEmuPANICKED; }
}
std::string text(ShinkiEmuBytes value, size_t maximum = 4096) {
    require(value.len <= maximum && (!value.len || value.data), "KRKR_TEXT_BOUND");
    if(!value.len) return {};
    require(!std::memchr(value.data, 0, value.len), "KRKR_TEXT_NUL");
    require(shinki::krkr::valid_utf8(reinterpret_cast<const char *>(value.data), value.len), "KRKR_TEXT_UTF8");
    return {reinterpret_cast<const char *>(value.data), value.len};
}
ShinkiEmuSurfaceInfo surface(ShinkiKrkrFrameInfo f) {
    // TVPWindowLayer::UpdateDrawBuffer presents this same final texture with
    // BlendFunc::DISABLE. Preserve that RGB presentation, not layer compositing.
    return {ShinkiEmuSURFACE_CPU, ShinkiEmuPIXEL_RGBA8, ShinkiEmuCOLOR_SRGB,
        ShinkiEmuALPHA_IGNORED, ShinkiEmuROWS_TOP_DOWN,
        {f.logical_width, f.logical_height}, {f.width, f.height}, f.stride};
}
#ifdef SHINKI_SHARED_CPU_POOL
using Frames = shinki::CpuFramePool<3>;
using Slot = Frames::Slot;
#else
// Compatibility for standalone builds using the older vendored C header.
struct Frames;
struct Slot {
    Frames *pool;
    std::atomic<unsigned> leases{0};
    std::unique_ptr<uint8_t[]> pixels;
    size_t capacity = 0, length = 0;
    ShinkiEmuFrameIdentity identity{};
    ShinkiEmuSurfaceInfo info{};
    uint64_t timestamp = 0;
};
struct Frames {
    std::atomic<unsigned> owners{1};
    std::array<Slot, 3> slots;
    Frames() { for(auto &slot : slots) slot.pool = this; }
    void release() { if(owners.fetch_sub(1, std::memory_order_acq_rel) == 1) delete this; }
};
struct FramesRelease { void operator()(Frames *pool) const noexcept { pool->release(); } };
void release_frame(void *owner) noexcept {
    auto slot = static_cast<Slot *>(owner);
    auto pool = slot->pool;
    slot->leases.fetch_sub(1, std::memory_order_release);
    pool->release();
}
#endif
struct Input { ShinkiKrkrEvent event{}; std::string characters; };
struct Session {
    const uint64_t epoch;
    ShinkiEmuHostServices host;
    shinki::krkr::NativeAudio audio;
    ShinkiEmuWindowState window;
    std::string game, resources, writable;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable wake;
    std::atomic<bool> cancelled{false};
    shinki::krkr::Lifecycle lifecycle;
    bool opened = false, ended = false;
    ShinkiEmuStatus failure = ShinkiEmuOK;
    ShinkiEmuError failure_error{};
    ShinkiEmuStatus host_failure = ShinkiEmuOK;
    ShinkiEmuError host_failure_error{};
    std::vector<Input> input;
    std::array<bool, 96> held_keys{};
#ifdef SHINKI_SHARED_CPU_POOL
    Frames::Handle frames = Frames::create();
#else
    std::unique_ptr<Frames, FramesRelease> frames{new Frames};
#endif
    Slot *latest = nullptr;
    uint64_t output_epoch = 1, generation = 0;
    std::atomic<uint64_t> request_id{0};
    Session(const ShinkiEmuOpenRequest &r) : epoch(r.session_epoch), host(r.host), window(r.window) { input.reserve(256); }
    bool stopping() const {
        return cancelled.load(std::memory_order_acquire) || host.cancellation.is_cancelled(host.cancellation.context, epoch) != 0;
    }
    void cancel() noexcept {
        if(!cancelled.exchange(true, std::memory_order_acq_rel)) {
            audio.cancel();
            if(host.window.invalidate) host.window.invalidate(host.window.context, epoch, 1);
            if(host.text.invalidate) host.text.invalidate(host.text.context, epoch, 1);
        }
        wake.notify_all();
    }
    static uint32_t is_cancelled(void *p) { return static_cast<Session *>(p)->stopping(); }
    void remember_host_failure(ShinkiEmuStatus status, const ShinkiEmuError &detail) {
        std::lock_guard<std::mutex> lock(mutex);
        if(host_failure == ShinkiEmuOK) {
            host_failure = status;
            host_failure_error = detail;
        }
    }
    void begin_native_operation() {
        std::lock_guard<std::mutex> lock(mutex);
        host_failure = ShinkiEmuOK;
    }
    void check_host_result(ShinkiEmuStatus status, ShinkiEmuError detail, const char *fallback) {
        if(status == ShinkiEmuOK) return;
        if(!detail.code_len && !detail.message_len) error(&detail, fallback);
        remember_host_failure(status, detail);
        throw Failure(status, detail);
    }
    static int32_t modal(void *p, const ShinkiKrkrModalRequest *r, ShinkiKrkrModalResponse *out) {
        auto &s = *static_cast<Session *>(p);
        try {
            require(!s.stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
            std::array<ShinkiEmuWindowButton, 16> buttons{};
            for(uint32_t i = 0; i < r->button_count; ++i)
                buttons[i] = {i, 0, {r->buttons[i].data, static_cast<size_t>(r->buttons[i].bytes)}};
            ShinkiEmuWindowRequest request{};
            request.session_epoch = s.epoch; request.context_epoch = 1; request.request_id = ++s.request_id;
            request.kind = ShinkiEmuWINDOW_MODAL;
            request.flags = r->has_input ? ShinkiEmuMODAL_TEXT_INPUT : 0;
            request.caption = {r->caption.data, static_cast<size_t>(r->caption.bytes)};
            request.text = {r->message.data, static_cast<size_t>(r->message.bytes)};
            request.initial_text = {r->initial_text.data, static_cast<size_t>(r->initial_text.bytes)};
            request.buttons = buttons.data(); request.button_count = r->button_count;
            spdlog::info("KRKR_HOST_MODAL request_id={} caption={} message={}", request.request_id,
                std::string_view(reinterpret_cast<const char *>(r->caption.data), r->caption.bytes),
                std::string_view(reinterpret_cast<const char *>(r->message.data), r->message.bytes));
            require(s.host.window.request, "KRKR_MODAL_SERVICE_REQUIRED", ShinkiEmuUNSUPPORTED);
            ShinkiEmuWindowResult result{};
            result.input = {out->text, static_cast<size_t>(out->text_capacity), 0};
            ShinkiEmuError e{};
            s.lifecycle.waiting(true);
            const auto status = s.host.window.request(s.host.window.context, &request, &result, &e);
            s.lifecycle.waiting(false);
            s.check_host_result(status, e, "KRKR_MODAL_FAILED");
            require(!s.stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
            require((result.valid_fields & ShinkiEmuWINDOW_RESULT_MODAL) && result.selected_button < r->button_count &&
                result.input.data == out->text && result.input.capacity == out->text_capacity && result.input.len <= out->text_capacity,
                "KRKR_MODAL_RESPONSE");
            out->kind = 1; out->button_index = result.selected_button; out->text_bytes = result.input.len;
            return 0;
        } catch(const Failure &e) {
            ShinkiEmuError detail{};
            if(e.has_detail) detail = e.detail; else error(&detail, e.what());
            s.remember_host_failure(e.status, detail);
            return e.status;
        }
        catch(...) { return ShinkiEmuCORE_ERROR; }
    }
    void publish(shinki::krkr::NativeSession &native) {
        Slot *target = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex);
#ifdef SHINKI_SHARED_CPU_POOL
            target = frames->writable(latest);
#else
            for(auto &slot : frames->slots)
                if(&slot != latest && slot.leases.load(std::memory_order_acquire) == 0) {
                    target = &slot;
                    slot.identity = {}; // No input may borrow this slot during readback.
                    break;
                }
#endif
        }
        if(!target) return; // Bounded backpressure; dirty canvas remains pending.
        const auto info = native.frame_info();
        target->length = static_cast<size_t>(info.stride) * info.height;
        if(target->capacity < target->length) {
            target->pixels.reset(new uint8_t[target->length]);
            target->capacity = target->length;
        }
        native.copy_frame(info, target->pixels.get(), target->length);
        target->info = surface(info);
        target->timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
        std::lock_guard<std::mutex> lock(mutex);
        if(latest && std::memcmp(&latest->info, &target->info, sizeof(target->info))) ++output_epoch;
        target->identity = {epoch, output_epoch, ++generation};
        latest = target;
    }
    ShinkiEmuWindowResult window_request(uint32_t kind, uint32_t flags, ShinkiEmuBytes text) {
        require(!stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
        if(!host.window.request)
            check_host_result(ShinkiEmuUNSUPPORTED, {}, "KRKR_WINDOW_SERVICE_REQUIRED");
        ShinkiEmuWindowRequest r{};
        r.session_epoch = epoch; r.context_epoch = 1; r.request_id = ++request_id;
        r.kind = kind; r.flags = flags; r.text = text;
        ShinkiEmuWindowResult result{}; ShinkiEmuError e{};
        const auto status = host.window.request(host.window.context, &r, &result, &e);
        check_host_result(status, e, "KRKR_WINDOW_REQUEST_FAILED");
        return result;
    }
    static bool fullscreen(void *p, bool enabled) {
        auto &s = *static_cast<Session *>(p);
        const auto result = s.window_request(ShinkiEmuWINDOW_FULLSCREEN,
            enabled ? ShinkiEmuFULLSCREEN_BORDERLESS : ShinkiEmuFULLSCREEN_WINDOWED, {});
        require((result.valid_fields & ShinkiEmuWINDOW_RESULT_MODE) &&
            result.fullscreen <= ShinkiEmuFULLSCREEN_EXCLUSIVE, "KRKR_WINDOW_MODE_RESPONSE");
        return result.fullscreen != ShinkiEmuFULLSCREEN_WINDOWED;
    }
    static void caption(void *p, const std::string &value) {
        static_cast<Session *>(p)->window_request(ShinkiEmuWINDOW_TITLE, 0,
            {reinterpret_cast<const uint8_t *>(value.data()), value.size()});
    }
    void run() noexcept {
        ShinkiKrkrBootOptions options{reinterpret_cast<const uint8_t *>(game.data()), game.size(),
            reinterpret_cast<const uint8_t *>(resources.data()), resources.size(),
            reinterpret_cast<const uint8_t *>(writable.data()), writable.size(),
            {window.drawable_width, window.drawable_height, window.focused, 1}, {this, is_cancelled, modal, fullscreen, caption}};
        std::unique_ptr<shinki::krkr::NativeSession> native;
        ShinkiEmuError e{};
        auto status = boundary(&e, [&] {
            begin_native_operation();
            require(!stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
            native = std::make_unique<shinki::krkr::NativeSession>(options);
            if(audio.enabled()) TVPInstallHostAudioRenderer();
            native->boot(options);
            require(!stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
            publish(*native);
            {
                std::lock_guard<std::mutex> lock(mutex); opened = true;
            }
            wake.notify_all();
            auto previous = Clock::now();
            auto previous_wait = native->modal_wait_ns();
            std::vector<Input> pending; pending.reserve(256);
            std::vector<ShinkiKrkrEvent> events; events.reserve(256);
            while(!stopping()) {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    wake.wait_for(lock, std::chrono::nanoseconds(native->frame_interval_ns()), [&] { return stopping() || !input.empty(); });
                    input.swap(pending);
                }
                events.clear();
                for(auto &item : pending) {
                    item.event.text_utf8 = reinterpret_cast<const uint8_t *>(item.characters.data());
                    item.event.text_bytes = item.characters.size();
                    events.push_back(item.event);
                }
                const auto now = Clock::now();
                const auto waiting = native->modal_wait_ns();
                const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous).count();
                const auto active_elapsed = elapsed - static_cast<int64_t>(waiting - previous_wait);
                previous = now;
                previous_wait = waiting;
                // A script may handle a failed request. Only retain its first
                // cause for the current native operation, not subsequent ticks.
                begin_native_operation();
                const auto elapsed_ns = static_cast<uint64_t>(std::max<int64_t>(0, active_elapsed));
                const auto audio_status = audio.advance(elapsed_ns, TVPMixHostAudio);
                require(audio_status == ShinkiEmuOK, "KRKR_AUDIO_WRITE", audio_status);
                const auto result = native->advance(elapsed_ns, events.data(), static_cast<uint32_t>(events.size()));
                pending.clear();
                if(lifecycle.observe(result)) {
                    spdlog::info("KRKR_FINISHED exit_code={}", result.exit_code);
                    break;
                }
                if(result.frame_changed) publish(*native);
            }
            if(!stopping()) {
                const auto audio_status = audio.flush();
                require(audio_status == ShinkiEmuOK, "KRKR_AUDIO_FLUSH", audio_status);
            }
        });
        if(status != ShinkiEmuOK && status != ShinkiEmuCANCELLED) {
            std::lock_guard<std::mutex> lock(mutex);
            if(host_failure != ShinkiEmuOK) {
                status = host_failure;
                e = host_failure_error;
            }
        }
        if(native) {
            ShinkiEmuError cleanup_error{};
            const auto cleanup_status = boundary(&cleanup_error, [&] { native->shutdown(); });
            native.reset();
            if(cleanup_status != ShinkiEmuOK) {
                runtime_poisoned.store(true);
                if(status == ShinkiEmuOK || status == ShinkiEmuCANCELLED) {
                    status = cleanup_status; e = cleanup_error;
                }
            }
        }
        std::error_code cleanup;
        if(!writable.empty()) std::filesystem::remove_all(std::filesystem::u8path(writable), cleanup);
        if(cleanup && status == ShinkiEmuOK) { status = ShinkiEmuCORE_ERROR; error(&e, "KRKR_WRITABLE_CLEANUP"); }
        {
            std::lock_guard<std::mutex> lock(mutex);
            failure = status; failure_error = e; ended = true;
            lifecycle.end(status);
        }
        wake.notify_all();
    }
};
std::atomic<bool> occupied{false};
std::atomic<uint64_t> temporary_id{0};
Session &session(ShinkiEmuSession handle) { require(handle, "KRKR_SESSION_NULL"); return *static_cast<Session *>(handle); }
void window_state(const ShinkiEmuWindowState &w) {
    require(w.drawable_width && w.drawable_height && std::isfinite(w.scale_factor) && w.scale_factor > 0 && w.focused <= 1 && w.suspended <= 1, "KRKR_WINDOW_STATE");
}
uint32_t key(const std::string &name) {
    if(name.size() == 4 && name.compare(0, 3, "Key") == 0 && name[3] >= 'A' && name[3] <= 'Z') return name[3] - 'A' + 1;
    if(name.size() == 6 && name.compare(0, 5, "Digit") == 0 && name[5] >= '0' && name[5] <= '9') return name[5] - '0' + 27;
    static constexpr const char *names[] = {"Escape","Enter","Tab","Backspace","Space","Insert","Delete","Home","End","PageUp","PageDown","ArrowLeft","ArrowRight","ArrowUp","ArrowDown","ControlLeft","ControlRight","ShiftLeft","ShiftRight","AltLeft","AltRight","F1","F2","F3","F4","F5","F6","F7","F8","F9","F10","F11","F12","Numpad0","Numpad1","Numpad2","Numpad3","Numpad4","Numpad5","Numpad6","Numpad7","Numpad8","Numpad9","NumpadEnter","NumpadAdd","NumpadSubtract","NumpadMultiply","NumpadDivide","Minus","Equal","Comma","Period","Slash","Semicolon","Quote","BracketLeft","BracketRight","Backslash","Backquote"};
    for(uint32_t i = 0; i < std::size(names); ++i) if(name == names[i]) return i + 37;
    throw Failure(ShinkiEmuUNSUPPORTED, "KRKR_PHYSICAL_KEY_UNSUPPORTED");
}
ShinkiEmuStatus initialize(const ShinkiEmuDiagnostics *d, ShinkiEmuError *e) noexcept {
    return boundary(e, [&] {
        require(d && d->header.size >= sizeof(*d) && d->header.version == ShinkiEmuABI_VERSION, "KRKR_DIAGNOSTICS_HEADER");
        require(!occupied.load(), "KRKR_INITIALIZE_ACTIVE", ShinkiEmuINVALID_STATE);
        auto sink = std::make_shared<shinki::krkr::NativeLog>(*d);
        for(const char *name : {"core", "tjs2", "plugin"}) {
            if(auto logger = spdlog::get(name)) logger->sinks().assign(1, sink);
            else spdlog::register_logger(std::make_shared<spdlog::logger>(name, sink));
        }
        spdlog::set_default_logger(spdlog::get("core"));
        spdlog::set_level(spdlog::level::debug);
    });
}
ShinkiEmuStatus describe(ShinkiEmuDescriptor *out, ShinkiEmuError *e) noexcept {
    return boundary(e, [&] {
        require(out, "KRKR_DESCRIPTOR_NULL");
        static const ShinkiEmuBytes formats[] = {literal("xp3"), literal("tjs")};
        *out = {{sizeof(*out), ShinkiEmuABI_VERSION}, literal("krkr"), literal("krkr2"), literal("0.1.0"), shinki_cpu_behavior, formats, 2, nullptr, 0,
            literal("KrKr2"), literal("KiriKiri"), {}};
    });
}
ShinkiEmuStatus probe(ShinkiEmuBytes path, ShinkiEmuProbeResult *out, ShinkiEmuError *e) noexcept {
    if(out) *out = {};
    return boundary(e, [&] {
        require(out && path.len, "KRKR_PROBE_ARGUMENT");
        const auto p = std::filesystem::absolute(std::filesystem::u8path(text(path)));
        const auto directory = std::filesystem::is_directory(p) ? p : p.parent_path();
        const bool loose = std::filesystem::is_regular_file(directory / "startup.tjs");
        require(loose || std::filesystem::is_regular_file(directory / "data.xp3"), "KRKR_NO_MATCH", ShinkiEmuNO_MATCH);
        static thread_local std::string identity;
        identity = directory.lexically_normal().u8string();
        *out = {{reinterpret_cast<const uint8_t *>(identity.data()), identity.size()},
            loose ? literal("tjs") : literal("xp3"), loose ? 9400u : 9300u, 0};
    });
}
ShinkiEmuStatus open(const ShinkiEmuOpenRequest *r, ShinkiEmuOpenResult *out, ShinkiEmuError *e) noexcept {
    if(out) *out = {};
    return boundary(e, [&] {
        require(r && out && r->header.size >= sizeof(*r) && r->header.version == ShinkiEmuABI_VERSION && r->session_epoch, "KRKR_OPEN_HEADER");
        require(r->game_path.len, "KRKR_GAME_PATH_EMPTY");
        require(r->host.header.size >= sizeof(r->host) && r->host.header.version == ShinkiEmuABI_VERSION && r->host.cancellation.is_cancelled, "KRKR_HOST_HEADER");
        require(!r->host.window.request || r->host.window.invalidate, "KRKR_WINDOW_CANCELLATION_REQUIRED");
        require(!r->configuration_count, "KRKR_CONFIGURATION_UNSUPPORTED", ShinkiEmuUNSUPPORTED);
        require(!r->module_owner, "KRKR_MODULE_OWNER_UNSUPPORTED");
        require(!r->render_extent.width && !r->render_extent.height, "KRKR_RENDER_EXTENT_UNSUPPORTED");
        window_state(r->window);
        require(!runtime_poisoned.load(), "KRKR_PREVIOUS_TEARDOWN_FAILED", ShinkiEmuINVALID_STATE);
        require(!occupied.exchange(true), "KRKR_SESSION_ACTIVE", ShinkiEmuINVALID_STATE);
        std::unique_ptr<Session> s;
        try {
            s = std::make_unique<Session>(*r);
            require(s->audio.bind(*r) == ShinkiEmuOK, "KRKR_AUDIO_SERVICE");
            auto path = std::filesystem::absolute(std::filesystem::u8path(text(r->game_path)));
            if(!std::filesystem::is_directory(path)) path = path.parent_path();
            s->game = path.u8string();
#if defined(SHINKI_EMU_STATIC_CORE) && defined(__ANDROID__)
            {
                std::lock_guard<std::mutex> lock(static_resources_mutex);
                require(!static_resources.empty(), "KRKR_RESOURCE_ROOT_MISSING", ShinkiEmuINVALID_STATE);
                s->resources = static_resources;
            }
#elif defined(_WIN32)
            HMODULE module = nullptr; wchar_t filename[32768];
            require(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&open), &module), "KRKR_MODULE_PATH", ShinkiEmuCORE_ERROR);
            const auto n = GetModuleFileNameW(module, filename, static_cast<DWORD>(std::size(filename)));
            require(n && n < std::size(filename), "KRKR_MODULE_PATH", ShinkiEmuCORE_ERROR);
            const auto module_path = std::filesystem::path(filename);
#else
            Dl_info info{};
            require(dladdr(reinterpret_cast<void *>(&open), &info) && info.dli_fname, "KRKR_MODULE_PATH", ShinkiEmuCORE_ERROR);
            const auto module_path = std::filesystem::u8path(info.dli_fname);
#endif
#if defined(SHINKI_EMU_STATIC_CORE) && defined(__APPLE__)
            s->resources = (module_path.parent_path() / "cores/krkr2/Resources").u8string();
#elif !(defined(SHINKI_EMU_STATIC_CORE) && defined(__ANDROID__))
            s->resources = (module_path.parent_path() / "Resources").u8string();
#endif
#if defined(SHINKI_EMU_STATIC_CORE) && defined(__ANDROID__)
            const auto temporary_root = std::filesystem::u8path(static_resources).parent_path();
#elif defined(__ANDROID__)
            require(module_path.is_absolute() && std::filesystem::is_directory(std::filesystem::u8path(s->resources)),
                "KRKR_RESOURCE_ROOT_INVALID", ShinkiEmuINVALID_STATE);
            if(s->stopping()) throw NativeCancelled();
            std::filesystem::path temporary_root;
            try { temporary_root = shinki::krkr::android::activate(); }
            catch(...) {
                if(s->stopping()) throw NativeCancelled();
                throw;
            }
            if(s->stopping()) throw NativeCancelled();
#else
            const auto temporary_root = std::filesystem::temp_directory_path();
#endif
            const auto temporary = temporary_root / ("shinki-krkr2-" + std::to_string(
#if defined(_WIN32)
                GetCurrentProcessId()
#else
                getpid()
#endif
                ) + "-" + std::to_string(++temporary_id));
            require(std::filesystem::create_directory(temporary), "KRKR_WRITABLE_CREATE", ShinkiEmuCORE_ERROR);
            s->writable = temporary.u8string();
            s->worker = std::thread([p = s.get()] { p->run(); });
            std::unique_lock<std::mutex> lock(s->mutex);
            while(!s->opened && !s->ended) {
                s->wake.wait_for(lock, std::chrono::milliseconds(10));
                if(s->stopping()) { lock.unlock(); s->cancel(); lock.lock(); }
            }
            if(s->failure != ShinkiEmuOK) throw Failure(s->failure, s->failure_error);
            require(!s->stopping(), "KRKR_CANCELLED", ShinkiEmuCANCELLED);
            require(s->latest, "KRKR_CANVAS_MISSING", ShinkiEmuCORE_ERROR);
            out->context_epoch = 1; out->output_epoch = s->output_epoch; out->surface = s->latest->info;
            lock.unlock(); out->session = s.release();
        } catch(...) {
            if(s) {
                s->cancel();
                if(s->worker.joinable()) s->worker.join();
                else if(!s->writable.empty()) std::filesystem::remove_all(std::filesystem::u8path(s->writable));
            }
            occupied.store(false);
            throw;
        }
    });
}
ShinkiEmuStatus input(ShinkiEmuSession handle, const ShinkiEmuInputEvent *events, size_t count, ShinkiEmuError *e) noexcept {
    return boundary(e, [&] {
        auto &s = session(handle);
        require(count <= 4096 && (!count || events), "KRKR_INPUT_BOUND");
        std::lock_guard<std::mutex> lock(s.mutex);
        require(!s.ended && !s.stopping(), "KRKR_SESSION_STOPPED", ShinkiEmuINVALID_STATE);
        require(s.input.size() + count * 2 <= 4096, "KRKR_INPUT_CAPACITY", ShinkiEmuCAPACITY);
        for(size_t i = 0; i < count; ++i) {
            const auto &v = events[i]; Input item;
            require(v.pressed <= 1 && v.repeat <= 1 && std::isfinite(v.x) && std::isfinite(v.y), "KRKR_INPUT_VALUE");
            if(v.kind == ShinkiEmuINPUT_KEY) {
                item.event.kind = 1; item.event.key_code = key(text(v.physical_key, 64));
                item.event.key_state = !v.pressed ? 1 : v.repeat ? 2 : 0;
                const auto code = item.event.key_code;
                s.held_keys[code] = v.pressed != 0;
                item.event.modifiers = (s.held_keys[52] || s.held_keys[53] ? 2u : 0u) |
                    (s.held_keys[54] || s.held_keys[55] ? 1u : 0u) |
                    (s.held_keys[56] || s.held_keys[57] ? 4u : 0u);
                s.input.push_back(std::move(item));
                const auto logical = text(v.logical_key, 64);
                if(v.pressed && !logical.empty() && (logical.size() == 1 || static_cast<unsigned char>(logical[0]) >= 128) && static_cast<unsigned char>(logical[0]) >= 32) {
                    Input typed; typed.event.kind = 5; typed.characters = logical; s.input.push_back(std::move(typed));
                }
                continue;
            } else if(v.kind == ShinkiEmuINPUT_WINDOW) {
                window_state(v.window);
                item.event.kind = 6; item.event.value = v.window.focused && !v.window.suspended;
                if(!item.event.value) s.held_keys.fill(false);
            } else if(v.kind == ShinkiEmuINPUT_POINTER_MOVE || v.kind == ShinkiEmuINPUT_POINTER_BUTTON ||
                      v.kind == ShinkiEmuINPUT_POINTER_CANCEL) {
                const bool cancelled = v.kind == ShinkiEmuINPUT_POINTER_CANCEL;
                const bool button = v.kind != ShinkiEmuINPUT_POINTER_MOVE;
                if(button)
                    require(v.button >= 1 && v.button <= 5, "KRKR_POINTER_BUTTON", ShinkiEmuUNSUPPORTED);
                const Slot *displayed = nullptr;
                for(auto &slot : s.frames->slots)
                    if(slot.identity.session_epoch == v.displayed.session_epoch && slot.identity.output_epoch == v.displayed.output_epoch &&
                        slot.identity.generation == v.displayed.generation && slot.identity.generation) { displayed = &slot; break; }
                const bool current_frame = displayed && v.displayed.output_epoch == s.output_epoch;
                if(cancelled) {
                    require(!v.displayed.session_epoch || v.displayed.session_epoch == s.epoch,
                        "KRKR_INPUT_STALE_FRAME", ShinkiEmuSTALE_CONTEXT);
                } else {
                    require(current_frame, "KRKR_INPUT_STALE_FRAME", ShinkiEmuSTALE_CONTEXT);
                }
                if(current_frame) {
                    item.event.x = static_cast<float>(v.x * displayed->info.logical.width / displayed->info.raster.width);
                    item.event.y = static_cast<float>(v.y * displayed->info.logical.height / displayed->info.raster.height);
                    require(std::isfinite(item.event.x) && std::isfinite(item.event.y) &&
                        static_cast<double>(item.event.x) >= INT32_MIN && static_cast<double>(item.event.x) <= INT32_MAX &&
                        static_cast<double>(item.event.y) >= INT32_MIN && static_cast<double>(item.event.y) <= INT32_MAX, "KRKR_POINTER_RANGE");
                }
                item.event.kind = 2;
                if(cancelled) {
                    // Input can be withdrawn after the displayed slot was recycled.
                    item.event.kind = ShinkiKrkrEvent::PointerCancel;
                    item.event.pointer_button = v.button - 1;
                    item.event.value = current_frame;
                } else if(button) {
                    s.input.push_back(item); item.event.kind = 3; item.event.pointer_button = v.button - 1; item.event.key_state = v.pressed ? 0 : 1;
                }
            } else if(v.kind == ShinkiEmuINPUT_WHEEL) {
                require(v.x == 0, "KRKR_HORIZONTAL_WHEEL_UNSUPPORTED", ShinkiEmuUNSUPPORTED);
                require(std::abs(v.y) <= static_cast<double>(INT32_MAX) / 120.0, "KRKR_WHEEL_RANGE");
                item.event.kind = 4; item.event.y = static_cast<float>(v.y);
            } else throw Failure(ShinkiEmuUNSUPPORTED, "KRKR_INPUT_KIND");
            s.input.push_back(std::move(item));
        }
        s.wake.notify_all();
    });
}
ShinkiEmuStatus state(ShinkiEmuSession handle, ShinkiEmuSessionState *out, ShinkiEmuError *e) noexcept {
    if(out) *out = {};
    return boundary(e, [&] { auto &s = session(handle); require(out, "KRKR_STATE_NULL"); std::lock_guard<std::mutex> lock(s.mutex); *out = {s.lifecycle.phase(), 0, 1, s.output_epoch, s.failure_error}; });
}
ShinkiEmuStatus frame(ShinkiEmuSession handle, ShinkiEmuFrameIdentity previous, ShinkiEmuFrameSurface *out, ShinkiEmuError *e) noexcept {
    if(out) *out = {};
    return boundary(e, [&] {
        auto &s = session(handle); require(out, "KRKR_FRAME_NULL"); std::lock_guard<std::mutex> lock(s.mutex);
        if(!s.latest) { out->state = ShinkiEmuFRAME_PENDING; return; }
        auto &slot = *s.latest; out->identity = slot.identity; out->info = slot.info; out->timestamp_ns = slot.timestamp;
        if(previous.session_epoch == slot.identity.session_epoch && previous.output_epoch == slot.identity.output_epoch && previous.generation == slot.identity.generation) {
            out->state = ShinkiEmuFRAME_UNCHANGED; return;
        }
#ifdef SHINKI_SHARED_CPU_POOL
        out->state = ShinkiEmuFRAME_READY;
        out->cpu = Frames::borrow(slot);
#else
        slot.pool->owners.fetch_add(1, std::memory_order_relaxed); slot.leases.fetch_add(1, std::memory_order_relaxed);
        out->state = ShinkiEmuFRAME_READY; out->cpu = {{slot.pixels.get(), slot.length}, &slot, release_frame};
#endif
    });
}
void cancel(ShinkiEmuSession handle) noexcept { if(handle) static_cast<Session *>(handle)->cancel(); }
ShinkiEmuStatus close(ShinkiEmuSession handle, ShinkiEmuError *e) noexcept {
    return boundary(e, [&] {
        std::unique_ptr<Session> s(&session(handle)); s->cancel();
        if(s->worker.joinable()) s->worker.join();
        occupied.store(false);
        if(const auto status = shinki::krkr::Lifecycle::close_status(s->failure); status != ShinkiEmuOK) {
            throw Failure(status, s->failure_error);
        }
    });
}
#if defined(__ANDROID__) && !defined(SHINKI_EMU_STATIC_CORE)
ShinkiEmuStatus android_context(void *vm, void *application, ShinkiEmuError *e) noexcept {
    return boundary(e, [&] {
        require(vm && application, "KRKR_ANDROID_CONTEXT_NULL");
        require(shinki::krkr::android::set_context(vm, application),
            "KRKR_ANDROID_CONTEXT_INVALID", ShinkiEmuINVALID_STATE);
    });
}
#endif
ShinkiEmuStatus extension(ShinkiEmuBytes name, uint32_t version, const void **out) noexcept {
    if (!out) return ShinkiEmuINVALID_ARGUMENT;
    *out = nullptr;
    if (!name.data) return ShinkiEmuINVALID_ARGUMENT;
    if (version != 1) return ShinkiEmuUNSUPPORTED;
    const std::string_view id(reinterpret_cast<const char *>(name.data), name.len);
    if (id == shinki::krkr::audio_name) {
        static const ShinkiEmuHeader marker{sizeof(ShinkiEmuHeader), ShinkiEmuAUDIO_OUTPUT_VERSION};
        *out = &marker;
        return ShinkiEmuOK;
    }
    if (id == "shinki.emu.cpu_frame") {
        static const ShinkiEmuCpuFrameV1 table{{sizeof(table), 1}, frame};
        *out = &table;
        return ShinkiEmuOK;
    }
    if (id == "shinki.emu.probe") {
        static const ShinkiEmuProbeV1 table{{sizeof(table), 1}, probe};
        *out = &table;
        return ShinkiEmuOK;
    }
    if (id == "shinki.emu.diagnostics") {
        static const ShinkiEmuDiagnosticsSinkV1 table{{sizeof(table), 1}, initialize};
        *out = &table;
        return ShinkiEmuOK;
    }
    constexpr std::string_view pointer_cancel_id = "shinki.emu.input_pointer_cancel";
    if(version == ShinkiEmuINPUT_POINTER_CANCEL_VERSION && name.len == pointer_cancel_id.size() && name.data &&
        std::memcmp(name.data, pointer_cancel_id.data(), pointer_cancel_id.size()) == 0) {
        static const ShinkiEmuHeader pointer_cancel{sizeof(pointer_cancel), ShinkiEmuABI_VERSION};
        *out = &pointer_cancel;
        return ShinkiEmuOK;
    }
#if defined(__ANDROID__) && !defined(SHINKI_EMU_STATIC_CORE)
    constexpr std::string_view context_id = "shinki.emu.android_context";
    if(version == ShinkiEmuANDROID_CONTEXT_VERSION && name.len == context_id.size() && name.data &&
        std::memcmp(name.data, context_id.data(), context_id.size()) == 0) {
        static const ShinkiEmuAndroidContextV1 context{{sizeof(context), ShinkiEmuABI_VERSION}, android_context};
        *out = &context;
        return ShinkiEmuOK;
    }
#endif
    return ShinkiEmuUNSUPPORTED;
}
const ShinkiEmuCoreApi api{{sizeof(ShinkiEmuCoreApi), ShinkiEmuABI_VERSION}, ShinkiEmuCORE_LAYOUT,
    describe, open, input, state, cancel, close, shinki_extensions_v1<extension>};
}
#if defined(SHINKI_EMU_STATIC_CORE) && defined(__ANDROID__)
extern "C" ShinkiEmuStatus shinki_emu_krkr2_set_resource_root(const uint8_t *path, size_t length) noexcept {
    return boundary(nullptr, [&] {
        std::lock_guard<std::mutex> lock(static_resources_mutex);
        require(shinki::krkr::android::initialized(), "KRKR_ANDROID_HOST_UNINITIALIZED", ShinkiEmuINVALID_STATE);
        require(path && length && !occupied.load(), "KRKR_RESOURCE_ROOT_STATE", ShinkiEmuINVALID_STATE);
        const auto root = std::filesystem::u8path(std::string(reinterpret_cast<const char *>(path), length));
        require(root.is_absolute() && std::filesystem::is_directory(root), "KRKR_RESOURCE_ROOT_INVALID");
        static_resources = root.u8string();
    });
}
#endif
#ifdef _WIN32
#define SHINKI_EMU_EXPORT extern "C" __declspec(dllexport)
#else
#define SHINKI_EMU_EXPORT extern "C" __attribute__((visibility("default")))
#endif
#ifdef SHINKI_EMU_STATIC_CORE
SHINKI_EMU_EXPORT ShinkiEmuStatus shinki_emu_krkr2_query(uint32_t version, const ShinkiEmuCoreApi **out) noexcept {
#else
SHINKI_EMU_EXPORT ShinkiEmuStatus shinki_emu_query(uint32_t version, const ShinkiEmuCoreApi **out) noexcept {
#endif
    if(!out) return ShinkiEmuINVALID_ARGUMENT;
    *out = version == ShinkiEmuABI_VERSION ? &api : nullptr;
    return *out ? ShinkiEmuOK : ShinkiEmuUNSUPPORTED;
}
