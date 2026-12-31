#include "AndroidHost.h"
#include "include/shinki_emu.h"
#include <jni.h>
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace {
std::mutex bootstrap;
std::atomic<bool> ready{false};
JavaVM *vm = nullptr;
jclass bridge = nullptr;
std::filesystem::path cache;

void check(JNIEnv *env, const char *message) {
    if(env->ExceptionCheck()) {
        env->ExceptionClear();
        throw std::runtime_error(message);
    }
}

class Scope {
    JavaVM *machine;
    bool attached = false;
public:
    JNIEnv *env = nullptr;
    explicit Scope(JavaVM *java) : machine(java) {
        auto status = java->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
        if(status == JNI_EDETACHED) {
            status = java->AttachCurrentThread(&env, nullptr);
            attached = status == JNI_OK;
        }
        if(status != JNI_OK) throw std::runtime_error("KRKR_JNI_ATTACH");
        if(env->PushLocalFrame(32) != JNI_OK) {
            if(attached) machine->DetachCurrentThread();
            throw std::runtime_error("KRKR_JNI_LOCAL_FRAME");
        }
    }
    ~Scope() {
        env->PopLocalFrame(nullptr);
        if(attached) machine->DetachCurrentThread();
    }
};

// JNI_OnLoad is private to the statically linked SDL archive. Calling it
// from the Java bridge makes FindClass use the Manager's class loader.
void JNICALL bindSDL(JNIEnv *env, jclass) {
    JavaVM *java = nullptr;
    if(env->GetJavaVM(&java) != JNI_OK || JNI_OnLoad(java, nullptr) == JNI_ERR) {
        if(!env->ExceptionCheck())
            env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), "KRKR_SDL_JNI");
    }
}

jobject call(JNIEnv *env, jobject object, const char *name, const char *sig) {
    auto type = env->GetObjectClass(object);
    check(env, name);
    auto method = env->GetMethodID(type, name, sig);
    check(env, name);
    auto value = env->CallObjectMethod(object, method);
    check(env, name);
    if(!value) throw std::runtime_error(name);
    return value;
}

void prepare(JNIEnv *env, JavaVM *java, jobject context) {
    if(vm && vm != java) throw std::runtime_error("KRKR_ANDROID_VM");
    if(bridge) return;
    auto loader = call(env, context, "getClassLoader", "()Ljava/lang/ClassLoader;");
    auto load = env->GetMethodID(env->GetObjectClass(loader), "loadClass",
                                 "(Ljava/lang/String;)Ljava/lang/Class;");
    check(env, "KRKR_CLASSLOADER");
    auto name = env->NewStringUTF("org.shinkirou.krk2.KrkrHost");
    check(env, "KRKR_ANDROID_HOST");
    auto type = static_cast<jclass>(env->CallObjectMethod(loader, load, name));
    check(env, "KRKR_ANDROID_HOST");
    JNINativeMethod methods[] = {{const_cast<char *>("bindSDL"), const_cast<char *>("()V"),
                                  reinterpret_cast<void *>(bindSDL)}};
    const int status = env->RegisterNatives(type, methods, 1);
    check(env, "KRKR_REGISTER_HOST");
    if(status != JNI_OK) throw std::runtime_error("KRKR_REGISTER_HOST");
    auto file = call(env, context, "getCacheDir", "()Ljava/io/File;");
    auto path = static_cast<jstring>(call(env, file, "getAbsolutePath", "()Ljava/lang/String;"));
    const auto *chars = env->GetStringUTFChars(path, nullptr);
    check(env, "KRKR_ANDROID_CACHE");
    if(!chars) throw std::runtime_error("KRKR_ANDROID_CACHE");
    cache = std::filesystem::u8path(chars);
    env->ReleaseStringUTFChars(path, chars);
    if(!cache.is_absolute()) throw std::runtime_error("KRKR_ANDROID_CACHE");
    bridge = static_cast<jclass>(env->NewGlobalRef(type));
    check(env, "KRKR_REGISTER_HOST");
    if(!bridge) throw std::runtime_error("KRKR_REGISTER_HOST");
    vm = java;
}
}

#ifdef SHINKI_EMU_STATIC_CORE
extern "C" ShinkiEmuStatus shinki_emu_krkr2_android_initialize(void *machine, void *host) noexcept {
    if(!machine || !host) return ShinkiEmuINVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> guard(bootstrap);
        auto *java = static_cast<JavaVM *>(machine);
        Scope scope(java);
        auto *env = scope.env;
        prepare(env, java, static_cast<jobject>(host));
        auto method = env->GetStaticMethodID(bridge, "initialize", "(Landroid/app/Activity;)V");
        check(env, "KRKR_INITIALIZE");
        ready.store(false);
        env->CallStaticVoidMethod(bridge, method, static_cast<jobject>(host));
        check(env, "KRKR_INITIALIZE");
        ready.store(true);
        return ShinkiEmuOK;
    } catch(...) {
        return ShinkiEmuCORE_ERROR;
    }
}
bool shinki::krkr::android::initialized() noexcept { return ready.load(); }
#else
bool shinki::krkr::android::set_context(void *machine, void *application) {
    if(!machine || !application) return false;
    std::lock_guard<std::mutex> guard(bootstrap);
    auto *java = static_cast<JavaVM *>(machine);
    Scope scope(java);
    prepare(scope.env, java, static_cast<jobject>(application));
    return true;
}
std::filesystem::path shinki::krkr::android::activate() {
    std::lock_guard<std::mutex> guard(bootstrap);
    if(!vm || !bridge) throw std::runtime_error("KRKR_ANDROID_CONTEXT_REQUIRED");
    Scope scope(vm);
    auto *env = scope.env;
    auto method = env->GetStaticMethodID(bridge, "initializeForActivation", "()V");
    check(env, "KRKR_ACTIVATE");
    env->CallStaticVoidMethod(bridge, method);
    check(env, "KRKR_ACTIVATE");
    return cache;
}
#endif
