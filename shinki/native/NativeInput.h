#pragma once
#include "NativeOwner.h"
#include <array>

namespace shinki::krkr {
// The session supplies its window operations. Input state and ABI event
// validation have no dependency on a scene, device or platform window.
struct InputTarget {
    void (*key)(unsigned int, bool);
    void (*move)(float, float);
    void (*button)(int, bool, float, float, bool);
    void (*wheel)(int, float, float);
    void (*text)(const std::string &);
    void (*focus)(bool);
    void (*close)();
};

class NativeInput {
    InputTarget target_;
    std::array<bool, 256> held_{};
    std::array<bool, 5> buttons_{};
    float x_ = 0, y_ = 0;
    double wheel_ = 0;
    void key(unsigned int code, bool pressed, bool repeated = false);
    void end_pointer(unsigned int button, bool cancelled);
public:
    explicit NativeInput(InputTarget target) : target_(target) {}
    void apply(const ShinkiKrkrEvent &event);
    void release();
};
}
