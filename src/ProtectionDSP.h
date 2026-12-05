#pragma once
#include "Biquad.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

struct ProtectionSettings {
    std::atomic<bool> subsonic{false}, limiter{false};
    std::atomic<float> cutoff{20.f}, ceilingDb{-1.f};
};

// Stereo Butterworth high-pass, 24 dB/oct; always warm, with wet/dry ramp.
class Subsonic {
    ProtectionSettings& settings_;
    double rate_, frequency_;
    float wet_=0;
    int tick_=0;
    std::array<std::array<Biquad,2>,2> filters_;
    void Configure() {
        for(auto& channel:filters_) {
            channel[0].SetHighPass(rate_,frequency_,0.541196100146197,true);
            channel[1].SetHighPass(rate_,frequency_,1.306562964876377,true);
        }
    }
public:
    Subsonic(ProtectionSettings& s,double rate):settings_(s),rate_(rate),frequency_(std::clamp(s.cutoff.load(),10.f,50.f)) { Configure(); }
    std::array<float,2> Process(float l,float r) {
        if(++tick_==128) {
            tick_=0;
            const double target=std::clamp(settings_.cutoff.load(),10.f,50.f);
            frequency_+=(target-frequency_)*(1-std::exp(-128/(rate_*.05)));
            Configure();
        }
        const float target=settings_.subsonic.load()?1.f:0.f;
        const float step=static_cast<float>(1/(rate_*.02));
        wet_+=std::clamp(target-wet_,-step,step);
        std::array<float,2> out{l,r};
        for(int c=0;c<2;++c) {
            const float filtered=filters_[c][1].Process(filters_[c][0].Process(out[c]));
            out[c]+=wet_*(filtered-out[c]);
        }
        return out;
    }
};

// Linked output sample-peak limiter: immediate attack, 100 ms release.
// No look-ahead latency; this is not an inter-sample true-peak limiter.
class OutputLimiter {
    ProtectionSettings& settings_;
    float gain_=1, release_;
public:
    OutputLimiter(ProtectionSettings& s,double rate):settings_(s),release_(static_cast<float>(std::exp(-1/(rate*.1)))) {}
    void Process(std::array<float,6>& out) {
        if(!settings_.limiter.load()) { gain_=1;return; }
        float peak=0;
        for(float& value:out) {
            if(!std::isfinite(value))value=0;
            peak=std::max(peak,std::abs(value));
        }
        const float ceiling=std::pow(10.f,std::clamp(settings_.ceilingDb.load(),-12.f,0.f)/20.f);
        const float target=peak>ceiling?ceiling/peak:1.f;
        gain_=std::min(target,release_*gain_+(1-release_));
        for(float& value:out)value*=gain_;
    }
};
