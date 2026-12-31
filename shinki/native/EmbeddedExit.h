#pragma once
#include "NativeLifecycle.h"
#include <memory>
#include <stdexcept>

namespace shinki::krkr {
// Platform termination may be requested outside the owner thread. Keep the
// slot alive until the last caller has finished, even across teardown.
class EmbeddedExit {
    inline static std::shared_ptr<SessionExit> active;
    std::shared_ptr<SessionExit> slot = std::make_shared<SessionExit>();
public:
    EmbeddedExit() {
        std::shared_ptr<SessionExit> expected;
        if(!std::atomic_compare_exchange_strong(&active, &expected, slot))
            throw std::logic_error("KRKR_BUSY");
    }
    EmbeddedExit(const EmbeddedExit &) = delete;
    EmbeddedExit &operator=(const EmbeddedExit &) = delete;
    ~EmbeddedExit() { std::atomic_store(&active, std::shared_ptr<SessionExit>{}); }
    static bool request(int code) noexcept {
        auto current = std::atomic_load(&active);
        if(!current) return false;
        current->request(code);
        return true;
    }
    ShinkiKrkrAdvanceResult result() const { return slot->snapshot(false); }
};
}
