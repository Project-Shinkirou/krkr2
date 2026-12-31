#include "HostModal.h"
#include <cassert>
#include <cstring>

int main() {
    using shinki::krkr::HostModal;
    HostModal fallback(nullptr, nullptr);
    if(fallback.show("title", "body", {}) != 0) return 1;
    int mode = 0;
    HostModal service(&mode, [](void *context, const ShinkiKrkrModalRequest *request,
                               ShinkiKrkrModalResponse *response) -> std::int32_t {
        if(request->caption.bytes != 5 || request->message.bytes != 4 ||
           request->button_count != 2 || request->has_input)
            return 1;
        const auto action = *static_cast<int *>(context);
        if(action == 3) return 5;
        response->kind = action == 1 ? 0 : 1;
        response->button_index = action == 2 ? 2 : 1;
        return 0;
    });
    const auto call = [&] { return service.show("title", "body", {"Yes", "No"}); };
    if(call() != 1) return 2;
    mode = 1;
    if(call() != -1) return 3;
    mode = 2;
    try { call(); return 4; } catch(const std::runtime_error &) {}
    mode = 3;
    try { call(); return 5; } catch(const NativeCancelled &) {}
    return 0;
}
