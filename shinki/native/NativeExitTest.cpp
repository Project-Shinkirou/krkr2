// Exercise the mobile owner boundary without creating a VM or a window.
// Only the TJS string representation is replaced in this standalone test.
#include <string>
using ttstr = std::string;
#define TJS_W(x) x
#include "EmbeddedExit.h"
#include "NativeLifecycle.h"

namespace {
struct Silent {};
struct Result {
    int calls = 0;
    int code = 0;
};

bool rejectOrphanExit() {
    try {
        shinki::krkr::absorb_exit_unwind<EAbort, Silent>(
            [] { return false; }, [] { TVPExitEmbeddedSession(17); });
    } catch(const EAbort &) {
        return true;
    }
    return false;
}
}

int main() {
    if(!rejectOrphanExit()) return 1;
    for(const int code : {0, 42, -1}) {
        Result result;
        TVPEmbeddedSessionHost host{
            &result, "gpu",
            [](void *, tTJSNI_BaseWindow *) {},
            [](void *, tTJSNI_BaseWindow *, iTVPTexture2D *, unsigned, unsigned) {},
            [](void *context, int value) {
                auto &out = *static_cast<Result *>(context);
                ++out.calls;
                out.code = value;
            },
            [](void *, iWindowLayer *, bool) { return false; },
            [](void *, iWindowLayer *, const std::string &) {}
        };
        if(!TVPInstallEmbeddedSessionHost(&host)) return 2;
        shinki::krkr::absorb_exit_unwind<EAbort, Silent>(
            [&] { return result.calls != 0; },
            [&] { TVPExitEmbeddedSession(code); });
        if(result.calls != 1 || result.code != code) return 3;
        if(!TVPRemoveEmbeddedSessionHost(&host)) return 4;
        if(!rejectOrphanExit()) return 5;
    }
}
