#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "motionplayer/EmotePlayer.h"
#include "motionplayer/ResourceManager.h"
#include "motionplayer/RuntimeSupport.h"

TEST_CASE("Restoring an empty timeline list stops all previous tracks") {
    auto snapshot = std::make_shared<motion::detail::MotionSnapshot>();
    snapshot->variableLabels = { "model" };
    snapshot->diffTimelineLabels = { "idle", "pose" };
    motion::Player player;
    player.loadFromSnapshot(snapshot);
    player.playTimeline(TJS_W("idle"), 0);
    REQUIRE(player.getTimelinePlaying(TJS_W("idle")));
    player.unserialize(motion::detail::makeDictionary({
        { "timelines", motion::detail::makeArray({}) },
    }));
    CHECK_FALSE(player.getTimelinePlaying(TJS_W("idle")));
    CHECK(player.countPlayingTimelines() == 0);

    const auto pose = motion::detail::makeDictionary({
        { "label", tTJSVariant(TJS_W("pose")) },
        { "currentTime", 3.0 },
        { "blendRatio", 0.25 },
    });
    player.unserialize(motion::detail::makeDictionary({
        { "timelines", motion::detail::makeArray({ pose, pose }) },
    }));
    CHECK(player.countPlayingTimelines() == 1);
    CHECK(player.getTimelinePlaying(TJS_W("pose")));
    CHECK(player.getTimelineBlendRatio(TJS_W("pose")) == Catch::Approx(0.25));
}

TEST_CASE("E-mote speed survives restore independently of Player speed") {
    motion::EmotePlayer player(motion::ResourceManager{});
    CHECK(player.getSpeed() == Catch::Approx(1000.0 / 60.0));
    player.setSpeed(20.0);
    auto saved = player.serialize();
    player.setSpeed(0.0);
    auto before = player.getProgress();
    player.progress(40.0);
    CHECK(player.getProgress() == before);
    player.unserialize(saved);
    CHECK(player.getSpeed() == Catch::Approx(20.0));
    player.unserialize(motion::detail::makeDictionary({}));
    CHECK(player.getSpeed() == Catch::Approx(20.0));
}
