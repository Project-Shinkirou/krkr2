#include "EmbeddedExit.h"
#include <thread>

int main() {
    using shinki::krkr::EmbeddedExit;
    if(EmbeddedExit::request(17)) return 1;
    for(const int code : {0, 42, -1, INT32_MIN, INT32_MAX}) {
        EmbeddedExit owner;
        if(owner.result().state) return 2;
        try {
            EmbeddedExit duplicate;
            return 3;
        } catch(const std::logic_error &) {}
        bool accepted = false;
        std::thread worker([&] { accepted = EmbeddedExit::request(code); });
        worker.join();
        auto result = owner.result();
        if(!accepted || result.state != 2 || result.exit_code != code ||
           result.frame_changed) return 4;
    }
    return EmbeddedExit::request(0) ? 5 : 0;
}
