#pragma once
#include "DSPProcessor.h"
#include "DSPSettings.h"
#include "ChannelDelay.h"
#include "TiltFilter.h"
#include <array>
class LiveDSP {
public:
    explicit LiveDSP(DSPSettings& settings, double sampleRate);
    std::array<double, 6> Process(double left, double right);
private:
    DSPSettings& settings_;
    LiveEQ equalizer_;
    Loudness loudness_;
    TiltFilter tilt_;
    Fir::Convolver fir_;
    Subsonic subsonic_;
    OutputLimiter limiter_;
    std::array<ChannelDelay,3> delays_;
    double sampleRate_;
    int bands_;
    bool subMono_;
    int activeSlope_=24,pendingSlope_=24;
    int activeLowSlope_=24,pendingLowSlope_=24;
    DSPProcessor active_, pending_;
    double activeLow_, activeHigh_, pendingLow_, pendingHigh_;
    int fadeSamples_, fadePosition_;
    double smooth_;
    std::array<double,3> gains_{};
    std::array<double, 3> targetDb_{};
    std::array<double, 3> targetGains_{1.0, 1.0, 1.0};
    void UpdateFilters();
};
