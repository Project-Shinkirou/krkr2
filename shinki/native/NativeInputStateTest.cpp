#include "NativeInput.h"
#include <string>

int main() {
    using namespace shinki::krkr;
    static int held, cancels, ups, wheel, closes;
    static bool lost;
    static std::string text;
    NativeInput input({
        [](unsigned, bool down) { held += down ? 1 : -1; },
        [](float, float) {},
        [](int, bool down, float x, float y, bool cancel) {
            if(!down) ++ups;
            if(cancel && x == 7 && y == 9) ++cancels;
        },
        [](int delta, float, float) { wheel += delta; },
        [](const std::string &value) { text = value; },
        [](bool focused) { lost = !focused && held == 0; },
        [] { ++closes; }
    });
    ShinkiKrkrEvent e{};
    e.kind = 1;
    e.key_code = 1;
    e.modifiers = 1;
    input.apply(e);
    if(held != 2) return 1;
    e.kind = 3;
    input.apply(e);
    e.kind = ShinkiKrkrEvent::PointerCancel;
    e.value = 1;
    e.x = 7;
    e.y = 9;
    input.apply(e);
    e.kind = 3;
    e.key_state = 1;
    input.apply(e);
    if(ups != 1 || cancels != 1) return 2;
    e.key_state = 0;
    input.apply(e);
    e.kind = 6;
    e.value = 0;
    input.apply(e);
    input.release();
    if(!lost || held || ups != 2 || cancels != 2) return 3;
    e.kind = 4;
    e.x = 0;
    e.y = 0.03125f;
    input.apply(e);
    input.apply(e);
    if(wheel != 7) return 4;
    e.kind = 5;
    const std::string value = "\xe6\x96\x87";
    e.text_utf8 = reinterpret_cast<const std::uint8_t *>(value.data());
    e.text_bytes = value.size();
    input.apply(e);
    e.kind = 10;
    input.apply(e);
    return text == value && closes == 1 ? 0 : 5;
}
