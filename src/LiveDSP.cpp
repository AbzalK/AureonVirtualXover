#include "LiveDSP.h"
#include <algorithm>
#include <cmath>
#include <utility>
namespace {
double Linear(double db) { return std::pow(10.0, db / 20.0); }
}
LiveDSP::LiveDSP(DSPSettings& s, double rate)
    : settings_(s), equalizer_(s.equalizer, rate), loudness_(s.loudness,rate), tilt_(s.tiltDb,rate),
      fir_(s.firProfile,static_cast<unsigned>(rate),s.firEnabled.load()), subsonic_(s.protection,rate), limiter_(s.protection,rate),
      delays_{ChannelDelay(rate,s.delayMs[0].load()),ChannelDelay(rate,s.delayMs[1].load()),ChannelDelay(rate,s.delayMs[2].load())}, sampleRate_(rate), bands_(s.bands.load()), subMono_(s.subMono.load() && bands_==3) {
    settings_.spectrum.BeginStream(static_cast<unsigned>(rate));
    settings_.outputClipped.store(false,std::memory_order_relaxed);
    fadeSamples_ = std::max(1, static_cast<int>(rate * 0.02));
    fadePosition_ = fadeSamples_;
    smooth_ = std::exp(-1.0 / (rate * 0.01));
    activeHigh_ = std::clamp(s.frequency.load(), 500.0, 8000.0);
    activeLow_ = std::clamp(s.lowFrequency.load(), 80.0, 1000.0);
    if (activeLow_ >= activeHigh_) activeLow_ = activeHigh_ * 0.5;
    pendingLow_ = activeLow_; pendingHigh_ = activeHigh_;
    activeSlope_=pendingSlope_=s.crossoverSlope.load();
    activeLowSlope_=pendingLowSlope_=s.lowCrossoverSlope.load();
    active_.Configure(rate, activeLow_, activeHigh_, bands_==0?2:bands_,activeSlope_,activeLowSlope_);
    pending_.Configure(rate, activeLow_, activeHigh_, bands_==0?2:bands_,activeSlope_,activeLowSlope_);
    gains_ = {0.0, 0.0, 0.0}; // fade in on stream start
}
void LiveDSP::UpdateFilters() {
    if (bands_==0 || fadePosition_ < fadeSamples_) return;
    const double low = std::clamp(settings_.lowFrequency.load(), 80.0, 1000.0);
    const double high = std::clamp(settings_.frequency.load(), 500.0, 8000.0);
    if (HasMidOutput(bands_) && low >= high) return;
    const int slope=settings_.crossoverSlope.load();
    const int lowSlope=settings_.lowCrossoverSlope.load();
    if (slope==activeSlope_ && lowSlope==activeLowSlope_ && std::abs(low-activeLow_) < 0.5 && std::abs(high-activeHigh_) < 0.5) return;
    pending_.Configure(sampleRate_, low, high, bands_,slope,lowSlope);
    pendingSlope_=slope;pendingLowSlope_=lowSlope;
    pendingLow_ = low; pendingHigh_ = high; fadePosition_ = 0;
}
std::array<double,6> LiveDSP::Process(double l, double r) {
    const auto detectOutputClip=[&](const std::array<double,6>& output) {
        const int routes[]={settings_.lowRoute.load(),settings_.midRoute.load(),settings_.highRoute.load()};
        for(int band=0;band<3;++band) {
            if(bands_!=0 && (routes[band]<0 || (band==1 && !HasMidOutput(bands_))))continue;
            for(int channel=0;channel<2;++channel) {
                const double value=output[band*2+channel];
                if(!std::isfinite(value) || std::abs(value)>=1.0) {
                    settings_.outputClipped.store(true,std::memory_order_relaxed);return;
                }
            }
        }
    };
    UpdateFilters();
    const auto equalized = equalizer_.Process(l, r);
    const auto tilted=tilt_.Process(equalized[0],equalized[1]);
    const auto compensated=loudness_.Process(tilted[0],tilted[1]);
    const auto convolved=fir_.Process(compensated[0],compensated[1],settings_.firEnabled.load(std::memory_order_relaxed));
    const auto filtered=subsonic_.Process(convolved[0],convolved[1]);
    l = filtered[0]; r = filtered[1];
    // Visualization only. The crossover receives the original double samples.
    settings_.spectrum.Push(static_cast<float>(l),static_cast<float>(r));
    if(bands_==0) { std::array<double,6> out{l,r,l,r,l,r}; limiter_.Process(out);detectOutputClip(out);return out; }
    auto out = active_.Process(l,r);
    if (fadePosition_ < fadeSamples_) {
        const auto next = pending_.Process(l,r);
        const double t = static_cast<double>(fadePosition_+1)/fadeSamples_;
        for (int i=0;i<6;++i) out[i] = out[i]*(1-t)+next[i]*t;
        if (++fadePosition_ >= fadeSamples_) {
            std::swap(active_,pending_);
            activeLow_=pendingLow_; activeHigh_=pendingHigh_;activeSlope_=pendingSlope_;activeLowSlope_=pendingLowSlope_;
        }
    }
    if(subMono_) {
        const double mono=out[0]*0.5+out[1]*0.5;
        out[0]=out[1]=mono;
    }
    const double db[3] = {settings_.lowGainDb.load(), settings_.midGainDb.load(), settings_.highGainDb.load()};
    const bool mute[3] = {settings_.lowMute.load(), settings_.midMute.load(), settings_.highMute.load()};
    for (int b=0;b<3;++b) {
        const auto delayed=delays_[b].Process(out[b*2],out[b*2+1],settings_.delayMs[b].load());
        out[b*2]=delayed[0];out[b*2+1]=delayed[1];
        const double clampedDb = std::clamp(db[b], -12.0, 0.0);
        if (clampedDb != targetDb_[b]) {
            targetDb_[b] = clampedDb;
            targetGains_[b] = Linear(clampedDb);
        }
        const double target = mute[b] ? 0.0 : targetGains_[b];
        gains_[b] = smooth_*gains_[b] + (1-smooth_)*target;
        out[b*2] *= gains_[b]; out[b*2+1] *= gains_[b];
    }
    limiter_.Process(out);
    detectOutputClip(out);
    return out;
}
