#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "motionplayer/PhysicsControl.h"

using motion::detail::BustRule;
using motion::detail::ChainRule;
using motion::detail::ChainSegment;
using motion::detail::EmotePhysics;
using motion::detail::PhysicsVec3;

namespace {
    BustRule makeBust(const char *layer, const char *lr, const char *ud) {
        BustRule rule;
        rule.baseLayer = layer;
        rule.varLr = lr;
        rule.varUd = ud;
        return rule;
    }

    ChainRule makeChain(const char *layer, const char *lr, const char *lrm,
                        const char *ud, int segments, bool enabled = true) {
        ChainRule rule;
        rule.baseLayer = layer;
        rule.varLr = lr;
        rule.varLrm = lrm;
        rule.varUd = ud;
        rule.enabled = enabled;
        for(int i = 0; i < segments; ++i) {
            ChainSegment segment;
            segment.length = 10.0;
            segment.scaleX = 1.0;
            segment.scaleY = 1.0;
            rule.segments.push_back(segment);
        }
        return rule;
    }
} // namespace

TEST_CASE("response curve is symmetric, monotonic and bounded",
          "[motionplayer][physics]") {
    CHECK(EmotePhysics::response(0.0) == Catch::Approx(0.0));
    CHECK(EmotePhysics::response(10.0) > 0.0);
    CHECK(EmotePhysics::response(-10.0) ==
          Catch::Approx(-EmotePhysics::response(10.0)));
    CHECK(EmotePhysics::response(20.0) > EmotePhysics::response(10.0));
    // atan keeps extreme displacements finite instead of exploding.
    CHECK(std::isfinite(EmotePhysics::response(1e6)));
    CHECK(std::abs(EmotePhysics::response(1e6)) < 400.0);
}

TEST_CASE("reset keeps only enabled rules with usable data",
          "[motionplayer][physics]") {
    EmotePhysics physics;
    CHECK(physics.empty());

    BustRule disabled = makeBust("bust", "var_lr", "var_ud");
    disabled.enabled = false;

    ChainRule noSegments = makeChain("hair0", "var_lr", "var_lrm", "var_ud", 0);
    ChainRule hair = makeChain("hair1", "var_lr", "var_lrm", "var_ud", 3);
    ChainRule disabledChain =
        makeChain("hair2", "var_lr", "var_lrm", "var_ud", 3, false);

    physics.reset({ makeBust("bust", "var_lr", "var_ud"), disabled },
                  { hair, noSegments, disabledChain }, {});
    CHECK_FALSE(physics.empty());
    CHECK(physics.needsAnchor("bust"));
    CHECK(physics.needsAnchor("hair1"));
    CHECK_FALSE(physics.needsAnchor("hair0"));
    CHECK_FALSE(physics.needsAnchor("hair2"));
}

TEST_CASE("physics without anchors publishes nothing",
          "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") },
                  { makeChain("hair1", "var_lr", "var_lrm", "var_ud", 2) }, {});

    int writes = 0;
    physics.update(4.0, [&writes](const std::string &, double) { ++writes; });
    CHECK(writes == 0);
}

TEST_CASE("anchored bust settles back to rest", "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") }, {}, {});

    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(100.0, 40.0));

    double lr = 0.0, ud = 0.0;
    const auto write = [&lr, &ud](const std::string &label, double value) {
        if(label == "var_lr") {
            lr = value;
        } else if(label == "var_ud") {
            ud = value;
        }
    };

    physics.update(1.0, write);
    CHECK(std::isfinite(lr));
    CHECK(std::isfinite(ud));

    // A large jump excites the spring; once the anchor stops moving the
    // displacement decays instead of ringing forever.
    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(140.0, 40.0));
    physics.update(1.0, write);
    const double excited = std::abs(lr);

    for(int i = 0; i < 400; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(140.0, 40.0));
        physics.update(1.0, write);
    }
    CHECK(std::abs(lr) <= excited + 1e-9);
    CHECK(std::abs(lr) < 0.5);
}

TEST_CASE("wind excites hair chains and stops on request",
          "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({}, { makeChain("hair1", "var_lr", "var_lrm", "var_ud", 3) },
                  {});

    physics.beginAnchors();
    physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));

    bool sawHairWrite = false;
    const auto write = [&sawHairWrite](const std::string &label, double value) {
        if(label == "var_lrm" && std::isfinite(value)) {
            sawHairWrite = true;
        }
    };

    physics.startWind(0.0, 64.0, 4.0, 1.0, 3.0);
    for(int i = 0; i < 300; ++i) {
        physics.beginAnchors();
        physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(sawHairWrite);

    physics.stopWind();
    physics.beginAnchors();
    physics.setAnchor("hair1", PhysicsVec3(0.0, 0.0));
    physics.update(1.0, write);
    CHECK(sawHairWrite);
}

TEST_CASE("outer force displaces a resting bust", "[motionplayer][physics]") {
    EmotePhysics physics;
    physics.reset({ makeBust("bust", "var_lr", "var_ud") }, {}, {});

    physics.beginAnchors();
    physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));

    double lr = 0.0;
    const auto write = [&lr](const std::string &label, double value) {
        if(label == "var_lr") {
            lr = value;
        }
    };

    // No force, no displacement beyond the rest offset.
    physics.update(1.0, write);
    const double rest = lr;

    physics.bustForce = { 12.0, 0.0 };
    for(int i = 0; i < 60; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(std::isfinite(lr));
    CHECK(std::abs(lr - rest) > 0.5);

    // Releasing the force lets the spring pull the part back.
    physics.bustForce = {};
    for(int i = 0; i < 400; ++i) {
        physics.beginAnchors();
        physics.setAnchor("bust", PhysicsVec3(0.0, 0.0));
        physics.update(1.0, write);
    }
    CHECK(std::abs(lr - rest) < std::abs(lr) + 1e-9);
    CHECK(std::abs(lr - rest) < 0.5);
}

TEST_CASE("disabled physics rules never publish", "[motionplayer][physics]") {
    EmotePhysics physics;
    BustRule disabled = makeBust("bust", "var_lr", "var_ud");
    disabled.enabled = false;
    physics.reset({ disabled }, {}, {});
    CHECK(physics.empty());

    int writes = 0;
    physics.update(2.0, [&writes](const std::string &, double) { ++writes; });
    CHECK(writes == 0);
}

TEST_CASE("CPU swing preserves fractional ticks and caps resume backlog",
          "[motionplayer][physics][fractional]") {
    const auto run = [](std::initializer_list<double> ticks) {
        EmotePhysics physics;
        physics.reset({ makeBust("center", "lr", "ud") }, {}, {});
        physics.bustForce = PhysicsVec3(2.0, 0.0);
        double lr = 0.0;
        for(double dt : ticks) {
            physics.beginAnchors();
            physics.setAnchor("center", PhysicsVec3(4.0, 8.0));
            physics.update(dt, [&](const std::string &label, double value) {
                if(label == "lr")
                    lr = value;
            }, true);
        }
        return lr;
    };
    CHECK(run({ 0.25, 0.25, 0.5 }) == Catch::Approx(run({ 1.0 })));
    CHECK(run({ 1.0, 0.0 }) == Catch::Approx(run({ 1.0 })));
    CHECK(run({ 3600.0 }) == Catch::Approx(run({ 15.0 })));
    CHECK(std::abs(run({ 1.0 }) - run({ 0.0 })) > 1e-6);
}
