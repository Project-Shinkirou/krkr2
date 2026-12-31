// Timeline control state and pure keyframe sampling from krkr2 v2.1.0.
#pragma once
#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <vector>

namespace motion::detail {
    inline double timelineBlendEaseWeight(double ease) {
        if(ease == 0.0) {
            return 1.0;
        }
        if(ease > 0.0) {
            return ease + 1.0;
        }
        return 1.0 / (1.0 - ease);
    }

    struct TimelineControlFrame {
        double time = 0.0;
        bool isTypeZero = true;
        float value = 0.0f;
        double easingWeight = 1.0;
    };

    struct TimelineControlTrack {
        std::string label;
        // Aligned to libkrkr2.so sub_66FC5C byte at track+8:
        // set when label is present in instantVariableList (player+0x4F8).
        bool instantVariable = false;
        std::vector<TimelineControlFrame> frames;
    };

    struct TimelineControlBinding {
        std::string label;
        double loopBegin = -1.0;
        double loopEnd = -1.0;
        double lastTime = -1.0;
        std::vector<TimelineControlTrack> tracks;
    };

    struct TimelineControlKeyframe {
        float value = 0.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };

    struct TimelineControlAnimatorState {
        std::deque<TimelineControlKeyframe> queue;
        bool active = false;
        float currentValue = 0.0f;
        float startValue = 0.0f;
        float targetValue = 0.0f;
        float progress = 1.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };

    struct TimelineState {
        std::string label;
        int flags = 0;
        bool playing = false;
        bool loop = false;
        double loopTime =
            -1.0; // from PSB; >=0 means loop, <0 means stop at end
        double totalFrames = 0.0;
        double currentTime = 0.0;
        double blendRatio = 1.0;
        bool wasPlaying = false; // for edge detection in dispatchEvents
        bool controlInitialized = false;
        double controlLastAppliedTime = 0.0;
        std::vector<int> controlFrameCursor;
        std::vector<float> controlTrackValues;
        std::vector<TimelineControlAnimatorState> controlTrackAnimators;
        TimelineControlAnimatorState blendAnimator;
        bool blendAutoStop = false;
    };

    template <typename Schedule, typename SetInstant>
    void resetTimelineControlState(TimelineState &state,
                                   const TimelineControlBinding &binding,
                                   double time, Schedule &&schedule,
                                   SetInstant &&setInstant) {
        state.controlFrameCursor.assign(binding.tracks.size(), -1);
        state.controlTrackValues.assign(binding.tracks.size(), 0.0f);
        state.controlTrackAnimators.assign(binding.tracks.size(), {});
        for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
            ++trackIndex) {
            const auto &track = binding.tracks[trackIndex];
            int cursor = -1;
            for(size_t frameIndex = 0; frameIndex < track.frames.size();
                ++frameIndex) {
                const auto &frame = track.frames[frameIndex];
                if(frame.time <= time) {
                    cursor = static_cast<int>(frameIndex);
                    continue;
                }
                break;
            }
            state.controlFrameCursor[trackIndex] = cursor;

            // Reset samples the active segment, not the track's last key: the
            // reference starts from the frame at/before the query time and
            // ramps from the previous content value over the following
            // interval (emoterunner.cpp:1021-1048 timelineValue). Taking the
            // last non-empty key here skipped loop2's first segment (frame0
            // -5/+10) and flipped the sign (G02).
            if(cursor < 0) {
                continue;
            }
            const auto &frame = track.frames[static_cast<size_t>(cursor)];
            if(frame.isTypeZero) {
                continue;
            }
            float previous = 0.0f;
            for(int i = 0; i < cursor; ++i) {
                const auto &earlier = track.frames[static_cast<size_t>(i)];
                if(!earlier.isTypeZero) {
                    previous = earlier.value;
                }
            }
            state.controlTrackValues[trackIndex] = previous;
            state.controlTrackAnimators[trackIndex].currentValue = previous;

            const size_t nextIndex = static_cast<size_t>(cursor + 1);
            const double transition = nextIndex < track.frames.size()
                ? std::max(track.frames[nextIndex].time - time - 1.0, 0.0)
                : 0.0;
            if(!track.instantVariable) {
                // Both main and difference channels are sampled per frame into
                // the control values; the base variables are never touched by
                // timeline playback (retail updateTimelineControl).
                schedule(trackIndex, frame.value, transition,
                         frame.easingWeight);
            } else {
                setInstant(track.label, static_cast<double>(frame.value),
                           transition, frame.easingWeight);
            }
        }
        state.controlInitialized = true;
        state.controlLastAppliedTime = time;
    }

    template <typename Schedule, typename SetInstant>
    void applyTimelineControlWindow(TimelineState &state,
                                    const TimelineControlBinding &binding,
                                    double targetTime, bool inclusiveEnd,
                                    Schedule &&schedule,
                                    SetInstant &&setInstant) {
        if(state.controlFrameCursor.size() != binding.tracks.size()) {
            state.controlFrameCursor.assign(binding.tracks.size(), -1);
        }
        if(state.controlTrackValues.size() < binding.tracks.size()) {
            state.controlTrackValues.resize(binding.tracks.size(), 0.0f);
        }
        if(state.controlTrackAnimators.size() < binding.tracks.size()) {
            state.controlTrackAnimators.resize(binding.tracks.size());
        }

        for(size_t trackIndex = 0; trackIndex < binding.tracks.size();
            ++trackIndex) {
            const auto &track = binding.tracks[trackIndex];
            if(track.label.empty() || track.frames.empty()) {
                continue;
            }
            if((state.flags & 4) != 0 && track.instantVariable) {
                continue;
            }

            int cursor = state.controlFrameCursor[trackIndex];
            const int lastCursor = static_cast<int>(track.frames.size()) - 1;
            if(cursor >= lastCursor) {
                continue;
            }

            while(cursor + 1 < static_cast<int>(track.frames.size())) {
                const auto nextIndex = static_cast<size_t>(cursor + 1);
                const auto &nextFrame = track.frames[nextIndex];
                const bool crossed = inclusiveEnd ? nextFrame.time <= targetTime
                                                  : nextFrame.time < targetTime;
                if(!crossed) {
                    break;
                }

                if(!nextFrame.isTypeZero &&
                   nextIndex + 1 < track.frames.size()) {
                    const auto &followingFrame = track.frames[nextIndex + 1];
                    const double transition =
                        std::max(followingFrame.time - targetTime - 1.0, 0.0);
                    if(!track.instantVariable) {
                        schedule(trackIndex, nextFrame.value, transition,
                                 nextFrame.easingWeight);
                    } else {
                        setInstant(track.label,
                                   static_cast<double>(nextFrame.value),
                                   transition, nextFrame.easingWeight);
                    }
                }

                cursor = static_cast<int>(nextIndex);
            }

            state.controlFrameCursor[trackIndex] = cursor;
        }

        state.currentTime = targetTime;
        state.controlLastAppliedTime = targetTime;
    }

} // namespace motion::detail
