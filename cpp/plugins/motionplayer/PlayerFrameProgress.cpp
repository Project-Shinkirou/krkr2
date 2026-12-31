// PlayerFrameProgress.cpp — frameProgress timeline/control stepping
// Split from PlayerRender.cpp for maintainability.
//
#include "PlayerInternal.h"
#include "MotionTraceWeb.h"
#include "ncbind.hpp"

using namespace motion::internal;

namespace {

    template <typename AnimatorState>
    bool stepQueuedAnimatorLike_0x67D01C(AnimatorState &state, double dt,
                                         double &outValue) {
        double remaining = std::max(dt, 0.0);

        while(remaining > 0.0) {
            if(!state.active) {
                if(state.queue.empty()) {
                    outValue = state.currentValue;
                    return false;
                }
                const auto frame = state.queue.front();
                state.queue.pop_front();
                state.startValue = state.currentValue;
                state.targetValue = frame.value;
                state.duration = std::max(frame.duration, 0.000001f);
                state.weight = frame.weight;
                state.progress = 0.0f;
                state.active = true;
            }

            const double remainingDuration =
                static_cast<double>(state.duration) *
                std::max(0.0f, 1.0f - state.progress);
            const double consume = std::min(remaining, remainingDuration);
            if(state.duration > 0.0f) {
                state.progress = static_cast<float>(std::min(
                    1.0,
                    static_cast<double>(state.progress) +
                        consume / static_cast<double>(state.duration)));
            } else {
                state.progress = 1.0f;
            }

            const double ratio = std::pow(
                std::clamp(static_cast<double>(state.progress), 0.0, 1.0),
                static_cast<double>(state.weight));
            state.currentValue = static_cast<float>(
                state.startValue +
                (state.targetValue - state.startValue) * ratio);
            remaining -= consume;

            if(state.progress >= 1.0f) {
                state.currentValue = state.targetValue;
                state.active = false;
            }

            if(consume <= 0.0) {
                break;
            }
        }

        outValue = state.currentValue;
        return state.active || !state.queue.empty();
    }

    double timelineBlendEaseWeightLike_0x6735AC(double ease) {
        if(ease == 0.0) {
            return 1.0;
        }
        if(ease > 0.0) {
            return ease + 1.0;
        }
        return 1.0 / (1.0 - ease);
    }

    double activeClipTime(const motion::detail::PlayerRuntime &runtime,
                          const motion::detail::MotionClip *clip) {
        if(clip) {
            if(const auto it = runtime.timelines.find(clip->label);
               it != runtime.timelines.end()) {
                return it->second.currentTime;
            }
        }

        for(const auto &label : runtime.playingTimelineLabels) {
            if(const auto it = runtime.timelines.find(label);
               it != runtime.timelines.end()) {
                return it->second.currentTime;
            }
        }
        return 0.0;
    }

} // anonymous namespace

namespace motion {

    void Player::scheduleTimelineControlAnimatorLike_0x671A50(
        detail::TimelineState &state, size_t trackIndex, float value,
        double transition, double easeWeight) {
        if(trackIndex >= state.controlTrackAnimators.size()) {
            state.controlTrackAnimators.resize(trackIndex + 1);
        }
        if(trackIndex >= state.controlTrackValues.size()) {
            state.controlTrackValues.resize(trackIndex + 1, 0.0f);
        }

        auto &animator = state.controlTrackAnimators[trackIndex];
        const float targetValue = value;
        if(transition <= 0.0) {
            animator.queue.clear();
            animator.active = false;
            animator.currentValue = targetValue;
            animator.startValue = targetValue;
            animator.targetValue = targetValue;
            animator.progress = 1.0f;
            animator.duration = 0.0f;
            animator.weight = static_cast<float>(easeWeight);
            state.controlTrackValues[trackIndex] = targetValue;
            return;
        }

        animator.queue.push_back(detail::TimelineControlKeyframe{
            targetValue,
            static_cast<float>(transition),
            static_cast<float>(easeWeight),
        });
        if(!animator.active && animator.queue.size() == 1 &&
           animator.progress >= 1.0f) {
            animator.startValue = animator.currentValue;
            animator.targetValue = animator.currentValue;
        }
    }

    void Player::setTimelineBlendLike_0x6735AC(const std::string &label,
                                               bool autoStop, double value,
                                               double transition, double ease) {
        if(!_runtime || label.empty()) {
            return;
        }

        auto timelineIt = _runtime->timelines.find(label);
        if(timelineIt == _runtime->timelines.end()) {
            return;
        }

        auto &state = timelineIt->second;
        state.label = label;
        state.blendAutoStop = autoStop;
        const float targetValue = static_cast<float>(value);
        const float easeWeight =
            static_cast<float>(timelineBlendEaseWeightLike_0x6735AC(ease));

        if(transition <= 0.0) {
            state.blendAnimator.queue.clear();
            state.blendAnimator.active = false;
            state.blendAnimator.currentValue = targetValue;
            state.blendAnimator.startValue = targetValue;
            state.blendAnimator.targetValue = targetValue;
            state.blendAnimator.progress = 1.0f;
            state.blendAnimator.duration = 0.0f;
            state.blendAnimator.weight = easeWeight;
            state.blendRatio = value;
            return;
        }

        state.blendAnimator.queue.push_back(detail::TimelineControlKeyframe{
            targetValue,
            static_cast<float>(transition),
            easeWeight,
        });
        if(!state.blendAnimator.active &&
           state.blendAnimator.queue.size() == 1 &&
           state.blendAnimator.progress >= 1.0f) {
            state.blendAnimator.startValue = state.blendAnimator.currentValue;
            state.blendAnimator.targetValue = state.blendAnimator.currentValue;
        }
        _emoteDirty = true;
    }

    void Player::stepTimelineControlAnimatorsLike_0x67D01C(double dt) {
        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            if(timelineIt == _runtime->timelines.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            for(size_t trackIndex = 0;
                trackIndex < state.controlTrackAnimators.size(); ++trackIndex) {
                double steppedValue =
                    trackIndex < state.controlTrackValues.size()
                    ? static_cast<double>(state.controlTrackValues[trackIndex])
                    : 0.0;
                const bool stillAnimating = stepQueuedAnimatorLike_0x67D01C(
                    state.controlTrackAnimators[trackIndex], dt, steppedValue);
                if(trackIndex >= state.controlTrackValues.size()) {
                    state.controlTrackValues.resize(trackIndex + 1, 0.0f);
                }
                state.controlTrackValues[trackIndex] =
                    static_cast<float>(steppedValue);
                if(stillAnimating) {
                    _emoteDirty = true;
                }
            }
        }
    }

    void Player::stepTimelineBlendAnimatorsLike_0x67D01C(double dt) {
        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            if(timelineIt == _runtime->timelines.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            double steppedBlend = state.blendRatio;
            const bool stillAnimating = stepQueuedAnimatorLike_0x67D01C(
                state.blendAnimator, dt, steppedBlend);
            state.blendRatio = steppedBlend;
            if(stillAnimating) {
                _emoteDirty = true;
            }
        }
    }

    void Player::refreshFixedControllerEvalOutputsLike_0x67D01C() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &binding : activeMotion->fixedControllerOutputs) {
            if(binding.label.empty()) {
                continue;
            }

            double value = 0.0;
            const auto *bucket =
                controllerAnimatorBucketLike_0x671228(binding.type);
            if(bucket != nullptr) {
                if(const auto it = bucket->find(binding.label);
                   it != bucket->end()) {
                    value = static_cast<double>(it->second.currentValue);
                } else if(const auto *state =
                              findControllerAnimatorStateLike_0x671228(
                                  binding.label)) {
                    value = static_cast<double>(state->currentValue);
                } else if(const auto it = _variableValues.find(binding.label);
                          it != _variableValues.end()) {
                    value = it->second;
                } else {
                    value = getVariable(detail::widen(binding.label));
                }
            } else if(const auto it = _variableValues.find(binding.label);
                      it != _variableValues.end()) {
                value = it->second;
            } else {
                value = getVariable(detail::widen(binding.label));
            }

            writeEvalResultValueLike_0x6C4668(binding.label, value);
        }
    }

    void Player::accumulateTimelineContributionLike_0x67C560(
        const std::string &label, double &value) {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion || label.empty()) {
            return;
        }

        for(const auto &timelineLabel : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(timelineLabel);
            const auto controlIt =
                activeMotion->timelineControlByLabel.find(timelineLabel);
            if(timelineIt == _runtime->timelines.end() ||
               controlIt == activeMotion->timelineControlByLabel.end()) {
                continue;
            }

            const auto &state = timelineIt->second;
            if((state.flags & 2) == 0) {
                continue;
            }

            const auto &binding = controlIt->second;
            for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
                ++trackIndex) {
                const auto &track = binding.tracks[trackIndex];
                if(track.instantVariable || track.frames.empty() ||
                   track.label != label ||
                   trackIndex >= state.controlTrackValues.size()) {
                    continue;
                }
                value +=
                    static_cast<double>(state.controlTrackValues[trackIndex]) *
                    state.blendRatio;
            }
        }
    }

    void Player::applyClampControlsLike_0x67C8A8() {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &binding : activeMotion->clampControls) {
            if(binding.varLr.empty() || binding.varUd.empty()) {
                continue;
            }

            const double range = binding.maxValue - binding.minValue;
            if(std::abs(range) <= 0.0000001) {
                continue;
            }

            double lrValue = 0.0;
            double udValue = 0.0;
            if(const auto it = _evalResultValues.find(binding.varLr);
               it != _evalResultValues.end()) {
                lrValue = it->second;
            } else if(const auto it = _variableValues.find(binding.varLr);
                      it != _variableValues.end()) {
                lrValue = it->second;
            } else {
                lrValue = getVariable(detail::widen(binding.varLr));
            }

            if(const auto it = _evalResultValues.find(binding.varUd);
               it != _evalResultValues.end()) {
                udValue = it->second;
            } else if(const auto it = _variableValues.find(binding.varUd);
                      it != _variableValues.end()) {
                udValue = it->second;
            } else {
                udValue = getVariable(detail::widen(binding.varUd));
            }

            double lrNorm = ((lrValue - binding.minValue) / range) * 2.0 - 1.0;
            double udNorm = ((udValue - binding.minValue) / range) * 2.0 - 1.0;

            if(lrNorm != 0.0 && udNorm != 0.0) {
                if(binding.type == 1) {
                    const double radius =
                        std::sqrt(lrNorm * lrNorm + udNorm * udNorm);
                    if(radius > 1.0) {
                        const double angle = std::atan2(udNorm, lrNorm);
                        lrNorm = std::cos(angle);
                        udNorm = std::sin(angle);
                    }
                } else {
                    double ratio = std::abs(lrNorm / udNorm);
                    if(ratio > 1.0) {
                        ratio = 1.0 / ratio;
                    }
                    const double invLen = 1.0 / std::sqrt(ratio * ratio + 1.0);
                    const double projX = lrNorm * invLen;
                    const double projY = udNorm * invLen;
                    const double projLen =
                        std::sqrt(projX * projX + projY * projY);
                    if(projLen > 0.0) {
                        const double scale =
                            (1.0 - std::cos(ratio * 1.57079633)) *
                                ((std::sin(projLen * 1.57079633) / projLen) -
                                 1.0) +
                            1.0;
                        lrNorm = projX * scale;
                        udNorm = projY * scale;
                    }
                }
            }

            double lrFinal = binding.minValue + range * (lrNorm + 1.0) * 0.5;
            const double udFinal =
                binding.minValue + range * (udNorm + 1.0) * 0.5;
            if(shouldMirrorEvalLabelLike_0x67C6B0(binding.varLr)) {
                lrFinal = -lrFinal;
            }
            writeEvalResultValueLike_0x6C4668(binding.varLr, lrFinal);
            writeEvalResultValueLike_0x6C4668(binding.varUd, udFinal);
        }
    }

    void Player::applyEvalResultPostProcessLike_0x67CC9C() {
        for(auto &entry : _evalResultList) {
            accumulateTimelineContributionLike_0x67C560(entry.label,
                                                        entry.value);
            double outputValue = entry.value;
            if(shouldMirrorEvalLabelLike_0x67C6B0(entry.label)) {
                outputValue = -outputValue;
            }
            writeEvalResultValueLike_0x6C4668(entry.label, outputValue);
        }

        applyClampControlsLike_0x67C8A8();

        // mouthControl talkLabel：face_talk 变化时同步到 talk 变量（口型）
        const auto *activeMotion =
            _runtime ? _runtime->activeMotion.get() : nullptr;
        if(activeMotion) {
            double faceTalk = 0.0;
            bool hasFaceTalk = false;
            if(const auto it = _evalResultValues.find("face_talk");
               it != _evalResultValues.end()) {
                faceTalk = it->second;
                hasFaceTalk = true;
            } else if(const auto it = _variableValues.find("face_talk");
                      it != _variableValues.end()) {
                faceTalk = it->second;
                hasFaceTalk = true;
            }
            if(hasFaceTalk) {
                for(const auto &binding :
                    activeMotion->fixedControllerOutputs) {
                    if(binding.type == 6 && binding.role == "talkLabel" &&
                       !binding.label.empty()) {
                        writeEvalResultValueLike_0x6C4668(binding.label,
                                                          faceTalk);
                    }
                }
            }
        }
    }

    void Player::preProgressPlayingTimelinesLike_0x671764(
        double dt, std::unordered_map<std::string, double> *prevTimes) {
        if(dt <= 0.0) {
            return;
        }

        const auto *activeMotion = _runtime->activeMotion.get();
        size_t writeIndex = 0;
        for(size_t readIndex = 0;
            readIndex < _runtime->playingTimelineLabels.size(); ++readIndex) {
            const std::string label =
                _runtime->playingTimelineLabels[readIndex];
            const auto it = _runtime->timelines.find(label);
            if(it == _runtime->timelines.end()) {
                continue;
            }

            auto &state = it->second;
            if(prevTimes != nullptr) {
                (*prevTimes)[label] = state.currentTime;
            }

            if(!state.playing) {
                continue;
            }

            state.wasPlaying = true;
            bool keepPlaying = true;

            const detail::TimelineControlBinding *binding = nullptr;
            if(activeMotion) {
                if(const auto controlIt =
                       activeMotion->timelineControlByLabel.find(label);
                   controlIt != activeMotion->timelineControlByLabel.end()) {
                    binding = &controlIt->second;
                }
            }

            if(!binding) {
                state.currentTime += dt;
                if(state.totalFrames > 0.0 &&
                   state.currentTime >= state.totalFrames) {
                    if(!detail::wrapTimelineCurrentTime(state.currentTime,
                                                        state.totalFrames,
                                                        state.loopTime)) {
                        state.playing = false;
                        keepPlaying = false;
                    }
                }
            } else {
                const auto stepInternalRoute = [this, &state,
                                                binding](double routeDt) {
                    if((state.flags & 2) == 0 || routeDt <= 0.0) {
                        return;
                    }

                    double steppedBlend = state.blendRatio;
                    const bool blendAnimating = stepQueuedAnimatorLike_0x67D01C(
                        state.blendAnimator, routeDt, steppedBlend);
                    state.blendRatio = steppedBlend;
                    if(blendAnimating) {
                        _emoteDirty = true;
                    }

                    if(state.controlTrackValues.size() <
                       binding->tracks.size()) {
                        state.controlTrackValues.resize(binding->tracks.size(),
                                                        0.0f);
                    }
                    if(state.controlTrackAnimators.size() <
                       binding->tracks.size()) {
                        state.controlTrackAnimators.resize(
                            binding->tracks.size());
                    }

                    for(size_t trackIndex = 0;
                        trackIndex < binding->tracks.size(); ++trackIndex) {
                        const auto &track = binding->tracks[trackIndex];
                        if(track.instantVariable || track.frames.empty()) {
                            continue;
                        }

                        double steppedValue = static_cast<double>(
                            state.controlTrackValues[trackIndex]);
                        const bool trackAnimating =
                            stepQueuedAnimatorLike_0x67D01C(
                                state.controlTrackAnimators[trackIndex],
                                routeDt, steppedValue);
                        state.controlTrackValues[trackIndex] =
                            static_cast<float>(steppedValue);
                        if(trackAnimating) {
                            _emoteDirty = true;
                        }
                    }
                };

                const double loopBegin = binding->loopBegin;
                const double loopEnd = binding->loopEnd;
                const double lastTime = binding->lastTime >= 0.0
                    ? binding->lastTime
                    : state.totalFrames;

                if(!state.controlInitialized ||
                   state.controlFrameCursor.size() != binding->tracks.size()) {
                    resetTimelineControlStateLike_0x671A50(
                        state, *binding, std::max(state.currentTime, 0.0));
                }

                if(loopBegin < 0.0) {
                    applyTimelineControlWindowLike_0x669E1C(
                        state, *binding, state.currentTime + dt, true);
                    stepInternalRoute(dt);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(lastTime <= state.currentTime ||
                       (state.blendAutoStop && !blendAnimatorPending)) {
                        state.currentTime = lastTime;
                        state.playing = false;
                        keepPlaying = false;
                    }
                } else if(loopEnd > loopBegin) {
                    double remaining = dt;
                    while(remaining > 0.0 &&
                          state.currentTime + remaining >= loopEnd) {
                        const double currentTime = state.currentTime;
                        const double segment =
                            std::max(loopEnd - currentTime, 0.0);
                        if(segment <= 0.0) {
                            // applyTimelineControlWindow sets currentTime to
                            // loopEnd; without wrapping, remaining never drops.
                            state.currentTime = loopBegin;
                            resetTimelineControlStateLike_0x671A50(
                                state, *binding, loopBegin);
                            remaining -= std::min(remaining, 1.0);
                            continue;
                        }
                        applyTimelineControlWindowLike_0x669E1C(state, *binding,
                                                                loopEnd, false);
                        remaining -= segment;
                        state.currentTime = loopBegin;
                        resetTimelineControlStateLike_0x671A50(state, *binding,
                                                               loopBegin);
                    }
                    applyTimelineControlWindowLike_0x669E1C(
                        state, *binding, state.currentTime + remaining, true);
                    stepInternalRoute(remaining);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(state.blendAutoStop && !blendAnimatorPending) {
                        state.playing = false;
                        keepPlaying = false;
                    }
                } else {
                    applyTimelineControlWindowLike_0x669E1C(
                        state, *binding, state.currentTime + dt, true);
                    stepInternalRoute(dt);

                    const bool blendAnimatorPending =
                        state.blendAnimator.active ||
                        !state.blendAnimator.queue.empty();
                    if(lastTime <= state.currentTime ||
                       (state.blendAutoStop && !blendAnimatorPending)) {
                        state.currentTime = lastTime;
                        state.playing = false;
                        keepPlaying = false;
                    }
                }
            }

            if(!keepPlaying && state.wasPlaying) {
                _runtime->pendingEvents.push_back({ 1, label, {} });
                state.wasPlaying = false;
            }

            if(state.playing && keepPlaying) {
                _runtime->playingTimelineLabels[writeIndex++] = label;
            }
        }
        _runtime->playingTimelineLabels.resize(writeIndex);
    }

    void Player::resetTimelineControlStateLike_0x671A50(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double time) {
        detail::resetTimelineControlState(
            state, binding, time,
            [this, &state, &binding](size_t trackIndex, float value, double transition,
                     double easeWeight) {
                // The legacy host reads only difference tracks from the
                // animator queue. Main tracks still drive base variables.
                if(!(state.flags & 2)) {
                    setVariableResolvedWeightLike_0x671228(
                        binding.tracks[trackIndex].label, value, transition,
                        easeWeight);
                    return;
                }
                scheduleTimelineControlAnimatorLike_0x671A50(
                    state, trackIndex, value, transition, easeWeight);
            },
            [this](const std::string &label, double value, double transition,
                   double easeWeight) {
                setVariableResolvedWeightLike_0x671228(label, value, transition, easeWeight);
            });
    }

    void Player::applyTimelineControlWindowLike_0x669E1C(
        detail::TimelineState &state,
        const detail::TimelineControlBinding &binding, double targetTime,
        bool inclusiveEnd) {
        detail::applyTimelineControlWindow(
            state, binding, targetTime, inclusiveEnd,
            [this, &state, &binding](size_t trackIndex, float value, double transition,
                     double easeWeight) {
                // The legacy host reads only difference tracks from the
                // animator queue. Main tracks still drive base variables.
                if(!(state.flags & 2)) {
                    setVariableResolvedWeightLike_0x671228(
                        binding.tracks[trackIndex].label, value, transition,
                        easeWeight);
                    return;
                }
                scheduleTimelineControlAnimatorLike_0x671A50(
                    state, trackIndex, value, transition, easeWeight);
            },
            [this](const std::string &label, double value, double transition,
                   double easeWeight) {
                setVariableResolvedWeightLike_0x671228(label, value, transition, easeWeight);
            });
    }

    void Player::applyTimelineControlFrameCrossingLike_0x67CD20(
        const std::unordered_map<std::string, double> &prevTimes) {
        const auto *activeMotion = _runtime->activeMotion.get();
        if(!activeMotion) {
            return;
        }

        for(const auto &label : _runtime->playingTimelineLabels) {
            const auto timelineIt = _runtime->timelines.find(label);
            const auto controlIt =
                activeMotion->timelineControlByLabel.find(label);
            if(timelineIt == _runtime->timelines.end() ||
               controlIt == activeMotion->timelineControlByLabel.end()) {
                continue;
            }

            auto &state = timelineIt->second;
            const auto &binding = controlIt->second;
            const auto prevIt = prevTimes.find(label);
            const double prevTime =
                prevIt != prevTimes.end() ? prevIt->second : state.currentTime;
            const bool rewound = !state.controlInitialized ||
                state.currentTime < prevTime ||
                state.controlFrameCursor.size() != binding.tracks.size();
            if(rewound) {
                // Aligned to sub_671A50: re-seek per-track cursors using the
                // timeline time before the current crossing scan.
                resetTimelineControlStateLike_0x671A50(state, binding,
                                                       std::max(prevTime, 0.0));
            }

            if((state.flags & 2) != 0 && (state.flags & 4) == 0) {
                // Aligned to sub_67CD20 + sub_6735AC:
                // crossed-frame entry into the internal route triggers a
                // timeline-level fade to 0 over 20 frames before the runtime
                // is marked as initialized.
                setTimelineBlendLike_0x6735AC(label, true, 0.0, 20.0, 0.0);
                state.flags |= 4;
            }

            for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
                ++trackIndex) {
                const auto &track = binding.tracks[trackIndex];
                if(track.label.empty() || track.frames.empty()) {
                    continue;
                }
                if((state.flags & 2) != 0 && !track.instantVariable) {
                    continue;
                }

                int cursor = trackIndex < state.controlFrameCursor.size()
                    ? state.controlFrameCursor[trackIndex]
                    : -1;
                size_t nextIndex =
                    cursor >= 0 ? static_cast<size_t>(cursor + 1) : 0;
                while(nextIndex < track.frames.size() &&
                      track.frames[nextIndex].time <= state.currentTime) {
                    const auto &frame = track.frames[nextIndex];
                    if(!frame.isTypeZero) {
                        setVariableResolvedWeightLike_0x671228(
                            track.label, static_cast<double>(frame.value),
                            frame.time, frame.easingWeight);
                    }
                    cursor = static_cast<int>(nextIndex);
                    ++nextIndex;
                }

                if(trackIndex >= state.controlFrameCursor.size()) {
                    state.controlFrameCursor.resize(trackIndex + 1, -1);
                }
                state.controlFrameCursor[trackIndex] = cursor;
            }

            state.controlLastAppliedTime = state.currentTime;
        }
    }

    void Player::applyTransformTweens() {
        if(!_coordTweenX.armed && !_coordTweenY.armed && !_scaleTweenX.armed &&
           !_scaleTweenY.armed && !_rotTween.armed)
            return;
        if(!_runtime || _runtime->nodes.empty()) {
            return;
        }
        auto &root = _runtime->nodes[0];
        const double tick = _frameTickCount;
        const double values[] = {
            _coordTweenX.value(tick), _coordTweenY.value(tick),
            _scaleTweenX.value(tick), _scaleTweenY.value(tick),
            _rotTween.value(tick)
        };
        bool changed = false;

        if(_coordTweenX.armed || _coordTweenY.armed) {
            const double x = _coordTweenX.armed ? values[0] : root.delta.posX;
            const double y = _coordTweenY.armed ? values[1] : root.delta.posY;
            if(root.delta.posX != x || root.delta.posY != y) {
                root.delta.posX = x;
                root.delta.posY = y;
                _pendingRootX = x;
                _pendingRootY = y;
                _hasPendingRootPos = true;
                changed = true;
            }
        }

        if(_scaleTweenX.armed || _scaleTweenY.armed) {
            const double sx =
                _scaleTweenX.armed ? values[2] : root.delta.scaleX;
            const double sy =
                _scaleTweenY.armed ? values[3] : root.delta.scaleY;
            if(root.delta.scaleX != sx || root.delta.scaleY != sy) {
                root.delta.scaleX = sx;
                root.delta.scaleY = sy;
                changed = true;
            }
        }

        if(_rotTween.armed) {
            // The tween runs in degrees (setRotate converts at the script
            // boundary); `_rotateAngle` mirrors it in radians for physics and
            // getAngleRad() (emoteplayerclass.cpp:842-868 keeps currAngle in
            // degrees and feeds radians to physics).
            const double angleDegrees = values[4];
            _rotateAngle = angleDegrees * 3.14159265358979323846 / 180.0;
            _emoteRotState.value = _rotateAngle;
            if(root.delta.angle != angleDegrees) {
                root.delta.angle = angleDegrees;
                changed = true;
            }
        }

        if(changed) {
            root.delta.dirty = true;
            _emoteDirty = true;
        }
        // Let subsequent direct setters own the finished channels.
        for(auto *tween : { &_coordTweenX, &_coordTweenY, &_scaleTweenX,
                            &_scaleTweenY, &_rotTween }) {
            if(tween->armed && tween->done(tick))
                tween->reset();
        }
    }

    void Player::resetTransformTweens() {
        _coordTweenX.reset();
        _coordTweenY.reset();
        _scaleTweenX.reset();
        _scaleTweenY.reset();
        _rotTween.reset();
    }

    bool Player::hasActiveTransformTweens() const {
        const double tick = _frameTickCount;
        const auto active = [tick](const detail::EmoteTween &tween) {
            return tween.armed && !tween.done(tick);
        };
        return active(_coordTweenX) || active(_coordTweenY) ||
            active(_scaleTweenX) || active(_scaleTweenY) || active(_rotTween);
    }

    void Player::frameProgress(double dt) {
        // Aligned to libkrkr2.so Player_progress_inner (0x6C106C):
        // _speed is a bool flag (play/pause). When false, skip progress
        // entirely.
        if(!_speed) {
            return;
        }
        const double actualDelta = dt;
        _frameLastTime = actualDelta;

        _evalResultValues.clear();

        // Aligned to Player_progress_inner (0x6C106C): player+480 is a
        // one-shot first-frame gate. While it is set, progress records the
        // incoming delta but does not advance player+1120/player+456.
        if(_queuing) {
            _allplaying = !_runtime->playingTimelineLabels.empty();
            _syncActive = _syncWaiting && _allplaying;
            return;
        }

        _frameLoopTime += actualDelta;
        _loopTime += actualDelta;
        _frameTickCount += actualDelta;
        applyTransformTweens();

        // Aligned to Player_preProgress (0x671764): timeline advancement
        // happens before controller stepping inside Player_progress.
        std::unordered_map<std::string, double> prevTimes;
        preProgressPlayingTimelinesLike_0x671764(actualDelta, &prevTimes);

        double remainingControllerStep = actualDelta;
        const auto stepControllerBucket = [this](auto &bucket,
                                                 double controllerDt) {
            for(auto &[label, state] : bucket) {
                double steppedValue = state.currentValue;
                const bool stillAnimating = stepQueuedAnimatorLike_0x67D01C(
                    state, controllerDt, steppedValue);
                writeEvalResultValueLike_0x6C4668(label, steppedValue);
                if(stillAnimating) {
                    _emoteDirty = true;
                }
            }
        };
        while(remainingControllerStep > 0.0) {
            const double controllerDt = std::min(remainingControllerStep, 1.1);
            // Aligned to 0x67D01C container order: type4 -> type5 -> type6
            // -> type8 -> type7, then generic eval animators.
            stepControllerBucket(_type4ControllerAnimators, controllerDt);
            stepControllerBucket(_type5ControllerAnimators, controllerDt);
            stepControllerBucket(_type6ControllerAnimators, controllerDt);
            stepControllerBucket(_type8ControllerAnimators, controllerDt);
            stepControllerBucket(_type7ControllerAnimators, controllerDt);
            refreshFixedControllerEvalOutputsLike_0x67D01C();
            remainingControllerStep -= controllerDt;
        }

        applyEvalResultPostProcessLike_0x67CC9C();

        // Camera velocity/friction moved to updateLayers pre-loop
        // (0x6BB360..0x6BB42C)

        // Inference from libkrkr2.so Player_progress_inner (0x6C106C):
        // player+456 is the selected clip/timeline eval time consumed by
        // Player_updateLayers (0x6BB33C), not an arbitrary primary-label entry.
        _clampedEvalTime = activeClipTime(*_runtime, selectActiveClip());

        // Scan PSB layers for action/sync events crossed this frame
        // Aligned to libkrkr2.so: updateLayers queues events during evaluation
        if(_runtime->activeMotion && actualDelta > 0) {
            for(const auto &[name, prev] : prevTimes) {
                const auto stateIt = _runtime->timelines.find(name);
                if(stateIt == _runtime->timelines.end()) {
                    continue;
                }
                if(stateIt->second.currentTime > prev) {
                    detail::scanLayerActions(*_runtime->activeMotion, prev,
                                             stateIt->second.currentTime,
                                             _runtime->pendingEvents);
                }
            }
        }

        _allplaying = !_runtime->playingTimelineLabels.empty();
        _syncActive = _syncWaiting && _allplaying;
    }


    void Player::dispatchPendingMotionEvents(iTJSDispatch2 *objthis) {
        if(!_runtime || _runtime->pendingEvents.empty() || !objthis) {
            return;
        }
        for(const auto &ev : _runtime->pendingEvents) {
            try {
                if(ev.type == 0) {
                    tTJSVariant p1(detail::widen(ev.param1));
                    tTJSVariant p2(detail::widen(ev.param2));
                    tTJSVariant *args[] = { &p1, &p2 };
                    objthis->FuncCall(0, TJS_W("onAction"), nullptr, nullptr, 2,
                                      args, objthis);
                } else if(ev.type == 1) {
                    objthis->FuncCall(0, TJS_W("onSync"), nullptr, nullptr, 0,
                                      nullptr, objthis);
                }
            } catch(...) {
            }
        }
        _runtime->pendingEvents.clear();
    }

    void Player::updateSwingPhysics(double frames) {
        auto &outputs = _runtime->physicsOutputs;
        outputs.clear();
        const auto &motion = _runtime->activeMotion;
        if(!motion || _physicsDisabled ||
           (motion->bustRules.empty() && motion->hairRules.empty() &&
            motion->partsRules.empty()))
            return;
        auto &physics = _runtime->physics;
        if(_runtime->physicsMotion.lock() != motion) {
            physics.reset(motion->bustRules, motion->hairRules, motion->partsRules);
            _runtime->physicsMotion = motion;
            if(_windState.active)
                physics.startWind(_windState.minAngle, _windState.maxAngle,
                                  _windState.amplitude, _windState.freqX,
                                  _windState.freqY);
        }
        if(physics.empty())
            return;
        physics.bustScale = _bustScale;
        physics.hairScale = _hairScale;
        physics.partsScale = _partsScale;
        physics.rotation = _rotateAngle;
        physics.bustForce = { _bustOuterForce.active ? _bustOuterForce.x : 0.0,
                               _bustOuterForce.active ? _bustOuterForce.y : 0.0,
                               0.0 };
        physics.hairForce = { _hairOuterForce.active ? _hairOuterForce.x : 0.0,
                               _hairOuterForce.active ? _hairOuterForce.y : 0.0,
                               0.0 };
        physics.partsForce = {
            _partsOuterForce.active ? _partsOuterForce.x : 0.0,
            _partsOuterForce.active ? _partsOuterForce.y : 0.0, 0.0
        };

        // Use the last completed geometry. A second Cocos evaluation would
        // advance child players and camera constraints twice per script tick.
        physics.beginAnchors();
        std::vector<const Player *> pending{ this };
        std::unordered_set<const Player *> visited;
        while(!pending.empty()) {
            const auto *player = pending.back();
            pending.pop_back();
            if(!player->_runtime || !visited.insert(player).second)
                continue;
            const auto &nodes = player->_runtime->nodes;
            for(const auto &node : nodes) {
                if(!physics.needsAnchor(node.layerName))
                    continue;
                double ax = node.accumulated.posX;
                double ay = node.accumulated.posY;
                const auto &v = node.vertices;
                if(v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f ||
                          v[3] != 0.0f || node.accumulated.m11 != 0.0) {
                    ax =
                        (static_cast<double>(v[0]) + v[2] + v[4] + v[6]) * 0.25;
                    ay =
                        (static_cast<double>(v[1]) + v[3] + v[5] + v[7]) * 0.25;
                }
                if(node.meshType == 1 &&
                   node.meshDivX >= 2 && node.meshDivY >= 2 &&
                   node.meshControlPoints.size() >=
                       static_cast<size_t>(node.meshDivX) * node.meshDivY * 2) {
                    const double fx = 0.5 * (node.meshDivX - 1);
                    const double fy = 0.5 * (node.meshDivY - 1);
                    const int x0 = static_cast<int>(std::floor(fx));
                    const int y0 = static_cast<int>(std::floor(fy));
                    const int x1 = std::min(x0 + 1, node.meshDivX - 1);
                    const int y1 = std::min(y0 + 1, node.meshDivY - 1);
                    const double tx = fx - x0;
                    const double ty = fy - y0;
                    auto gridPoint = [&](int gx, int gy) {
                        const size_t o =
                            (static_cast<size_t>(gy) * node.meshDivX +
                             static_cast<size_t>(gx)) *
                            2;
                        return std::pair<double, double>{
                            node.meshControlPoints[o],
                            node.meshControlPoints[o + 1]
                        };
                    };
                    const auto p00 = gridPoint(x0, y0);
                    const auto p10 = gridPoint(x1, y0);
                    const auto p01 = gridPoint(x0, y1);
                    const auto p11 = gridPoint(x1, y1);
                    const double topX =
                        p00.first + (p10.first - p00.first) * tx;
                    const double topY =
                        p00.second + (p10.second - p00.second) * tx;
                    const double botX =
                        p01.first + (p11.first - p01.first) * tx;
                    const double botY =
                        p01.second + (p11.second - p01.second) * tx;
                    ax = topX + (botX - topX) * ty;
                    ay = topY + (botY - topY) * ty;
                }
                physics.setAnchor(node.layerName, { ax, ay, 0.0 });
            }
            for(auto it = nodes.rbegin(); it != nodes.rend(); ++it) {
                if(it->nodeType == 3) {
                    if(auto *child = it->getChildPlayer())
                        pending.push_back(child);
                }
            }
        }
        physics.update(frames, [&outputs](const std::string &name, double value) {
            outputs[name] = value;
        }, true);
    }

    void Player::progressEmoteLike_sdl3(double deltaMs,
                                        iTJSDispatch2 *objthis) {
        ensureMotionLoaded();
        if(!_runtime) {
            return;
        }

        _runtime->pendingEvents.clear();
        if(deltaMs < 0.0 || deltaMs > 60000.0) {
            deltaMs = 0.0;
        }

        const double dtFrames = deltaMs * kMotionFramesPerMillisecond;
        _frameLastTime = dtFrames;

        // sdl3: clockPassed += mstime/speedRatio（仅 _playing）；立绘树固定
        // progress(0)。
        if(_speed && dtFrames > 0.0) {
            _frameLoopTime += dtFrames;
            _loopTime += dtFrames;
            _frameTickCount += dtFrames;
            preProgressPlayingTimelinesLike_0x671764(dtFrames, nullptr);
        }
        applyTransformTweens();
        // progress(0) 也须 face_talk→talk 与 clamp；否则口型 parameter 不刷新。
        applyEvalResultPostProcessLike_0x67CC9C();
        updateSwingPhysics(_speed ? dtFrames : 0.0);
        syncParameterEntriesFromVariablesLike_sdl3();

        if(_queuing) {
            _allplaying = !_runtime->playingTimelineLabels.empty();
            _syncActive = _syncWaiting && _allplaying;
        }

        _clampedEvalTime = 0.0;
        if(!_runtime->nodes.empty()) {
            updateLayersEmoteLike_sdl3();
        }
        calcBounds();
        dispatchPendingMotionEvents(objthis);

        _allplaying = !_runtime->playingTimelineLabels.empty();
        _syncActive = _syncWaiting && _allplaying;
    }

    void Player::progressMsLike_0x6D2A54(double deltaMs) {
        if(_runtime && detail::isEmoteLikeMotion(*_runtime)) {
            progressEmoteLike_sdl3(deltaMs, nullptr);
            return;
        }
        ensureMotionLoaded();
        if(deltaMs < 0 || deltaMs > 60000) {
            deltaMs = 0;
        }

        if(_runtime) {
            _runtime->pendingEvents.clear();
        }
        frameProgress(deltaMs * kMotionFramesPerMillisecond);
        if(_runtime && !_runtime->nodes.empty()) {
            updateLayers();
        }
        calcBounds();
        if(_runtime) {
            _runtime->pendingEvents.clear();
        }
    }

    tjs_error Player::progressCompatMethod(tTJSVariant *result,
                                           tjs_int numparams,
                                           tTJSVariant **param,
                                           iTJSDispatch2 *objthis) {
        auto *self =
            ncbInstanceAdaptor<Player>::GetNativeInstance(objthis, true);
        if(!self) {
            return TJS_E_INVALIDOBJECT;
        }

        if(!self->_runtime) {
            return TJS_E_FAIL;
        }

        self->ensureMotionLoaded();
        detail::MotionTraceProgressScope motionTraceScope(self, objthis);

        double delta = 0.0;
        if(numparams > 0 && param[0] && param[0]->Type() != tvtVoid) {
            delta = param[0]->AsReal();
        }
        if(delta < 0 || delta > 60000) {
            delta = 0;
        }

        // e-mote：走 sdl3 参考实现，不用 AI 反编译的 frameProgress+全量 phase3
        // 管线。 必须在 ensureMotionLoaded 之后判定（variableLabels 来自
        // activeMotion）。
        if(detail::isEmoteLikeMotion(*self->_runtime)) {
            self->progressEmoteLike_sdl3(delta, objthis);
            if(result) {
                *result = tTJSVariant(self->getProgressCompat());
            }
            return TJS_S_OK;
        }

        self->_runtime->pendingEvents.clear();
        self->frameProgress(delta * kMotionFramesPerMillisecond);
        const auto motionPath = self->_runtime && self->_runtime->activeMotion
            ? self->_runtime->activeMotion->path
            : std::string{};
        detail::logoChainTraceCheck(
            motionPath, "progressCompat.dt", "0x6D2A98", self->_clampedEvalTime,
            fmt::format("dt_ms*60/1000={:.6f}",
                        delta * kMotionFramesPerMillisecond),
            fmt::format("dt_frames={:.6f}", self->_frameLastTime),
            std::fabs(self->_frameLastTime -
                      delta * kMotionFramesPerMillisecond) < 0.000001,
            "progressCompat dt(ms)->frame conversion diverged from 0x6D2A98");

        if(!self->_runtime->nodes.empty()) {
            detail::logoChainTraceLogf(
                motionPath, "progressCompat.update", "0x6D2A98",
                self->_clampedEvalTime,
                "timelineCurrentTime={:.3f} pendingEvents={} nodes={}",
                self->_clampedEvalTime, self->_runtime->pendingEvents.size(),
                self->_runtime->nodes.size());
            self->updateLayers();
        }
        self->calcBounds();

        if(detail::logoSnapshotMarkEnabledForPath(motionPath) &&
           motionPath.find("m2logo.mtn") != std::string::npos &&
           self->_clampedEvalTime >= 0.0 && self->_clampedEvalTime <= 60.0) {
            std::fprintf(stderr,
                         "SNAPTIME motion=%s frame=%.3f playing=%d nodes=%zu\n",
                         motionPath.c_str(), self->_clampedEvalTime,
                         self->_allplaying ? 1 : 0,
                         self->_runtime ? self->_runtime->nodes.size() : 0);
        }

        if(detail::logoSnapshotMarkEnabledForPath(motionPath) &&
           motionPath.find("m2logo.mtn") != std::string::npos &&
           self->_clampedEvalTime >= 30.0 && self->_clampedEvalTime <= 50.0) {
            std::fprintf(stderr, "SHOTMARK motion=%s frame=%.3f\n",
                         motionPath.c_str(), self->_clampedEvalTime);
        }

        self->dispatchPendingMotionEvents(objthis);

        if(result) {
            *result = tTJSVariant(self->getProgressCompat());
        }
        return TJS_S_OK;
    }

} // namespace motion
