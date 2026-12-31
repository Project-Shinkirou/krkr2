#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "motionplayer/MotionTimeline.h"

namespace {
    using namespace motion::detail;

    TimelineControlFrame content(double time, float value,
                                 double easing = 0.0) {
        return { time, false, value, motion::detail::timelineBlendEaseWeight(easing) };
    }

    TimelineControlFrame emptyFrame(double time) {
        return { time, true, 0.0f, 1.0 };
    }

    struct RecordedAction {
        size_t trackIndex = 0;
        float value = 0.0f;
        double transition = 0.0;
        double easeWeight = 1.0;
    };

    struct RecordedInstant {
        std::string label;
        double value = 0.0;
        double transition = 0.0;
        double easeWeight = 1.0;
    };
} // namespace

TEST_CASE("control reset samples the active segment and reports actions",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.tracks = {
        { "nonInstant",
          false,
          { content(0, 10.0f), emptyFrame(2), content(6, 20.0f) } },
        { "instant", true, { emptyFrame(0), content(2, 5.0f) } },
        { "emptyActive",
          false,
          { content(0, 10.0f), emptyFrame(2), content(4, 7.0f) } },
        { "previous", false, { content(0, 3.0f), content(2, 8.0f) } },
    };
    // Time 3 selects the empty key of nonInstant at index 1; reset does not
    // schedule and keeps its control value at zero.
    TimelineState state;
    std::vector<RecordedAction> scheduled;
    std::vector<RecordedInstant> instants;
    resetTimelineControlState(
        state, binding, 3.0,
        [&](size_t index, float value, double transition, double easeWeight) {
            scheduled.push_back({ index, value, transition, easeWeight });
        },
        [&](const std::string &label, double value, double transition,
            double easeWeight) {
            instants.push_back({ label, value, transition, easeWeight });
        });
    CHECK(state.controlInitialized);
    CHECK(state.controlLastAppliedTime == Catch::Approx(3.0));
    CHECK(state.controlFrameCursor == std::vector<int>{ 1, 1, 1, 1 });
    CHECK(state.controlTrackValues ==
          std::vector<float>{ 0.0f, 0.0f, 0.0f, 3.0f });
    CHECK(state.controlTrackAnimators.size() == 4);
    CHECK(state.controlTrackAnimators[3].currentValue == Catch::Approx(3.0f));
    REQUIRE(scheduled.size() == 1);
    CHECK(scheduled[0].trackIndex == 3);
    CHECK(scheduled[0].value == Catch::Approx(8.0f));
    CHECK(scheduled[0].transition == Catch::Approx(0.0));
    CHECK(scheduled[0].easeWeight == Catch::Approx(1.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].label == "instant");
    CHECK(instants[0].value == Catch::Approx(5.0));
    CHECK(instants[0].transition == Catch::Approx(0.0));

    // At time 0 each first content key ramps toward its next key.
    TimelineControlBinding startBinding;
    startBinding.tracks = {
        { "nonInstant", false, { content(0, 10.0f), content(4, 20.0f) } },
        { "instant", true, { content(0, 4.0f), content(4, 8.0f) } },
        { "short", false, { content(0, 10.0f), content(2, 20.0f) } },
    };
    TimelineState startState;
    std::vector<RecordedAction> startScheduled;
    std::vector<RecordedInstant> startInstants;
    resetTimelineControlState(
        startState, startBinding, 0.0,
        [&](size_t index, float value, double transition, double easeWeight) {
            startScheduled.push_back({ index, value, transition, easeWeight });
        },
        [&](const std::string &label, double value, double transition,
            double easeWeight) {
            startInstants.push_back({ label, value, transition, easeWeight });
        });
    CHECK(startState.controlFrameCursor == std::vector<int>{ 0, 0, 0 });
    REQUIRE(startScheduled.size() == 2);
    CHECK(startScheduled[0].trackIndex == 0);
    CHECK(startScheduled[0].value == Catch::Approx(10.0f));
    CHECK(startScheduled[0].transition == Catch::Approx(3.0));
    CHECK(startScheduled[1].trackIndex == 2);
    CHECK(startScheduled[1].value == Catch::Approx(10.0f));
    CHECK(startScheduled[1].transition == Catch::Approx(1.0));
    REQUIRE(startInstants.size() == 1);
    CHECK(startInstants[0].label == "instant");
    CHECK(startInstants[0].value == Catch::Approx(4.0));
    CHECK(startInstants[0].transition == Catch::Approx(3.0));
}

TEST_CASE("control window crosses keys with inclusive and exclusive bounds",
          "[motionplayer][timeline][compute]") {
    TimelineControlBinding binding;
    binding.tracks = {
        { "main",
          false,
          { content(1, 10.0f), emptyFrame(3), content(5, 20.0f, 2.0),
            content(7, 30.0f) } },
        { "instant", true, { content(2, 4.0f), content(8, 8.0f) } },
    };
    TimelineState state;
    std::vector<RecordedAction> scheduled;
    std::vector<RecordedInstant> instants;
    const auto schedule = [&](size_t index, float value, double transition,
                              double easeWeight) {
        scheduled.push_back({ index, value, transition, easeWeight });
    };
    const auto setInstant = [&](const std::string &label, double value,
                                double transition, double easeWeight) {
        instants.push_back({ label, value, transition, easeWeight });
    };

    // Exclusive end at 5: keys at 1 and 3 cross, key at 5 does not. The key at
    // 5 is the next content key after empty key 3, so the action from key 1
    // uses transition = 5 - target(5) - 1 < 0 -> 0.
    applyTimelineControlWindow(state, binding, 5.0, false, schedule,
                               setInstant);
    CHECK(state.currentTime == Catch::Approx(5.0));
    CHECK(state.controlLastAppliedTime == Catch::Approx(5.0));
    CHECK(state.controlFrameCursor == std::vector<int>{ 1, 0 });
    REQUIRE(scheduled.size() == 1);
    CHECK(scheduled[0].trackIndex == 0);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[0].transition == Catch::Approx(0.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].label == "instant");
    CHECK(instants[0].value == Catch::Approx(4.0));
    CHECK(instants[0].transition == Catch::Approx(2.0));

    scheduled.clear();
    instants.clear();
    // Inclusive end at 5 crosses key 5 too. Its following key is at 7, so the
    // transition is 7 - 5 - 1 = 1 and the key easing is preserved.
    TimelineState inclusive;
    applyTimelineControlWindow(inclusive, binding, 5.0, true, schedule,
                               setInstant);
    CHECK(inclusive.controlFrameCursor == std::vector<int>{ 2, 0 });
    REQUIRE(scheduled.size() == 2);
    CHECK(scheduled[0].trackIndex == 0);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[1].value == Catch::Approx(20.0f));
    CHECK(scheduled[1].transition == Catch::Approx(1.0));
    CHECK(scheduled[1].easeWeight == Catch::Approx(3.0));
    REQUIRE(instants.size() == 1);
    CHECK(instants[0].value == Catch::Approx(4.0));
    CHECK(instants[0].transition == Catch::Approx(2.0));

    // Fade-out flags skip instant tracks entirely and leave their cursors at
    // the initial reset state.
    TimelineState faded;
    faded.flags = 4;
    faded.controlFrameCursor.assign(2, -1);
    scheduled.clear();
    instants.clear();
    applyTimelineControlWindow(faded, binding, 7.0, true, schedule, setInstant);
    CHECK(faded.controlFrameCursor == std::vector<int>{ 3, -1 });
    REQUIRE(scheduled.size() == 2);
    CHECK(scheduled[0].value == Catch::Approx(10.0f));
    CHECK(scheduled[1].value == Catch::Approx(20.0f));
    CHECK(instants.empty());
}
