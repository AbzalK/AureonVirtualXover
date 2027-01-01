#pragma once
#include "Biquad.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

struct ProtectionSettings {
    std::atomic<bool> subsonic{false}, limiter{false};
    std::atomic<double> cutoff{20.0}, ceilingDb{-1.0};
};

// Stereo Butterworth high-pass, 24 dB/oct; always warm, with wet/dry ramp.
class Subsonic {
    ProtectionSettings& settings_;
    double rate_, frequency_;
    double wet_=0;
    int tick_=0;
    std::array<Biquad, 2> filters_;
    void Configure() {
        filters_[0].SetHighPass(rate_,frequency_,0.541196100146197,true);
        filters_[1].SetHighPass(rate_,frequency_,1.306562964876377,true);
    }
public:
    Subsonic(ProtectionSettings& s,double rate):settings_(s),rate_(rate),frequency_(std::clamp(s.cutoff.load(),10.0,50.0)) { Configure(); }
    std::array<double,2> Process(double l,double r) {
        if(++tick_==128) {
            tick_=0;
            const double target=std::clamp(settings_.cutoff.load(),10.0,50.0);
            if (target != frequency_) {
                frequency_+=(target-frequency_)*(1-std::exp(-128/(rate_*.05)));
                Configure();
            }
        }
        const double target=settings_.subsonic.load()?1.0:0.0;
        const double step=1/(rate_*.02);
        wet_+=std::clamp(target-wet_,-step,step);
        std::array<double,2> out{l,r};
        const auto filtered = filters_[1].ProcessStereo(filters_[0].ProcessStereo(out));
        for (int c = 0; c < 2; ++c) out[c] += wet_ * (filtered[c] - out[c]);
        return out;
    }
};

// Linked output sample-peak limiter: immediate attack, 100 ms release.
// No look-ahead latency; this is not an inter-sample true-peak limiter.
class OutputLimiter {
    ProtectionSettings& settings_;
    double gain_=1, release_;
    double ceilingDb_ = 0, ceiling_ = 1;
public:
    OutputLimiter(ProtectionSettings& s,double rate):settings_(s),release_(std::exp(-1/(rate*.1))) {}
    void Process(std::array<double,6>& out) {
        if(!settings_.limiter.load()) { gain_=1;return; }
        double peak=0;
        for(double& value:out) {
            if(!std::isfinite(value))value=0;
            peak=std::max(peak,std::abs(value));
        }
        const double db = std::clamp(settings_.ceilingDb.load(), -12.0, 0.0);
        if (db != ceilingDb_) {
            ceilingDb_ = db;
            ceiling_ = std::pow(10.0, db / 20.0);
        }
        const double target=peak>ceiling_?ceiling_/peak:1.0;
        gain_=std::min(target,release_*gain_+(1-release_));
        for(double& value:out)value*=gain_;
    }
};
