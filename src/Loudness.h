#pragma once
#include "Biquad.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

struct LoudnessSettings {
    std::atomic<bool> enabled{false}, available{false};
    std::atomic<float> volumeDb{0}, referenceDb{-20}, strength{0.5f};
};
inline double LoudnessAmount(const LoudnessSettings& s) {
    const double volume=s.volumeDb.load(),reference=s.referenceDb.load(),strength=s.strength.load();
    if(!s.enabled.load() || !s.available.load() || !std::isfinite(volume) ||
        !std::isfinite(reference) || !std::isfinite(strength))return 0;
    return std::clamp((reference-volume)/40.0,0.0,1.0)*std::clamp(strength,0.0,1.0);
}
// A gentle listening-level contour, not a calibrated SPL/equal-loudness model.
class Loudness {
public:
    struct Response {
        std::array<Biquad,2> bass,treble;
        float trim=1;
        void Configure(double rate,double amount) {
            for(int c=0;c<2;++c) {
                bass[c].SetEqualizer(rate,120,12*amount,0.7071067811865476,1);
                treble[c].SetEqualizer(rate,4000,4*amount,0.7071067811865476,2);
            }
            // Reserve the sum of both shelf boosts; does not cure upstream PEQ overload.
            trim=static_cast<float>(std::pow(10.0,-16*amount/20));
        }
        std::array<float,2> Process(float l,float r) {
            return {treble[0].Process(bass[0].Process(l))*trim,treble[1].Process(bass[1].Process(r))*trim};
        }
        double Magnitude(double rate,double hz) const {
            return bass[0].Magnitude(rate,hz)*treble[0].Magnitude(rate,hz)*trim;
        }
    };
private:
    Response active_,pending_;
    LoudnessSettings& settings_;
    double rate_,amount_=0,target_=0;
    int length_,position_,poll_=0;
public:
    Loudness(LoudnessSettings& settings,double rate):settings_(settings),rate_(rate),
        length_(std::max(1,static_cast<int>(rate*.2))),position_(length_) {
        active_.Configure(rate,0);pending_.Configure(rate,0);
    }
    std::array<float,2> Process(float l,float r) {
        if(++poll_>=128) {
            poll_=0;const double requested=std::round(LoudnessAmount(settings_)*100)/100;
            if(position_>=length_ && requested!=amount_) {
                pending_.Configure(rate_,requested);target_=requested;position_=0;
            }
        }
        auto result=active_.Process(l,r);
        if(position_<length_) {
            const auto next=pending_.Process(l,r);
            const float t=static_cast<float>(++position_)/length_;
            for(int c=0;c<2;++c)result[c]=result[c]*(1-t)+next[c]*t;
            if(position_==length_){std::swap(active_,pending_);amount_=target_;}
        }
        return result;
    }
};
