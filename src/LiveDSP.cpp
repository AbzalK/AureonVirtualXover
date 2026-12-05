#include "LiveDSP.h"
#include <algorithm>
#include <cmath>
#include <utility>
namespace {
float Linear(float db) { return std::pow(10.0f, db / 20.0f); }
}
LiveDSP::LiveDSP(DSPSettings& s, double rate)
    : settings_(s), equalizer_(s.equalizer, rate), loudness_(s.loudness,rate), tilt_(s.tiltDb,rate),
      fir_(s.firProfile,static_cast<unsigned>(rate),s.firEnabled.load()), subsonic_(s.protection,rate), limiter_(s.protection,rate),
      delays_{ChannelDelay(rate,s.delayMs[0].load()),ChannelDelay(rate,s.delayMs[1].load()),ChannelDelay(rate,s.delayMs[2].load())}, sampleRate_(rate), bands_(s.bands.load()), subMono_(s.subMono.load() && bands_==3) {
    settings_.spectrum.BeginStream(static_cast<unsigned>(rate));
    settings_.outputClipped.store(false,std::memory_order_relaxed);
    fadeSamples_ = std::max(1, static_cast<int>(rate * 0.02));
    fadePosition_ = fadeSamples_;
    smooth_ = static_cast<float>(std::exp(-1.0 / (rate * 0.01)));
    activeHigh_ = std::clamp(s.frequency.load(), 500.0f, 8000.0f);
    activeLow_ = std::clamp(s.lowFrequency.load(), 80.0f, 1000.0f);
    if (activeLow_ >= activeHigh_) activeLow_ = activeHigh_ * 0.5f;
    pendingLow_ = activeLow_; pendingHigh_ = activeHigh_;
    activeSlope_=pendingSlope_=s.crossoverSlope.load();
    activeLowSlope_=pendingLowSlope_=s.lowCrossoverSlope.load();
    active_.Configure(rate, activeLow_, activeHigh_, bands_==0?2:bands_,activeSlope_,activeLowSlope_);
    pending_.Configure(rate, activeLow_, activeHigh_, bands_==0?2:bands_,activeSlope_,activeLowSlope_);
    gains_ = {0.0f, 0.0f, 0.0f}; // fade in on stream start
}
void LiveDSP::UpdateFilters() {
    if (bands_==0 || fadePosition_ < fadeSamples_) return;
    const float low = std::clamp(settings_.lowFrequency.load(), 80.0f, 1000.0f);
    const float high = std::clamp(settings_.frequency.load(), 500.0f, 8000.0f);
    if (HasMidOutput(bands_) && low >= high) return;
    const int slope=settings_.crossoverSlope.load();
    const int lowSlope=settings_.lowCrossoverSlope.load();
    if (slope==activeSlope_ && lowSlope==activeLowSlope_ && std::abs(low-activeLow_) < 0.5f && std::abs(high-activeHigh_) < 0.5f) return;
    pending_.Configure(sampleRate_, low, high, bands_,slope,lowSlope);
    pendingSlope_=slope;pendingLowSlope_=lowSlope;
    pendingLow_ = low; pendingHigh_ = high; fadePosition_ = 0;
}
std::array<float,6> LiveDSP::Process(float l, float r) {
    const auto detectOutputClip=[&](const std::array<float,6>& output) {
        const int routes[]={settings_.lowRoute.load(),settings_.midRoute.load(),settings_.highRoute.load()};
        for(int band=0;band<3;++band) {
            if(bands_!=0 && (routes[band]<0 || (band==1 && !HasMidOutput(bands_))))continue;
            for(int channel=0;channel<2;++channel) {
                const float value=output[band*2+channel];
                if(!std::isfinite(value) || std::abs(value)>=1.0f) {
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
    settings_.spectrum.Push(l,r); // Post-PEQ + loudness / pre-crossover analyzer tap.
    if(bands_==0) { std::array<float,6> out{l,r,l,r,l,r}; limiter_.Process(out);detectOutputClip(out);return out; }
    auto out = active_.Process(l,r);
    if (fadePosition_ < fadeSamples_) {
        const auto next = pending_.Process(l,r);
        const float t = static_cast<float>(fadePosition_+1)/fadeSamples_;
        for (int i=0;i<6;++i) out[i] = out[i]*(1-t)+next[i]*t;
        if (++fadePosition_ >= fadeSamples_) {
            std::swap(active_,pending_);
            activeLow_=pendingLow_; activeHigh_=pendingHigh_;activeSlope_=pendingSlope_;activeLowSlope_=pendingLowSlope_;
        }
    }
    if(subMono_) {
        const float mono=out[0]*0.5f+out[1]*0.5f;
        out[0]=out[1]=mono;
    }
    const float db[3] = {settings_.lowGainDb.load(), settings_.midGainDb.load(), settings_.highGainDb.load()};
    const bool mute[3] = {settings_.lowMute.load(), settings_.midMute.load(), settings_.highMute.load()};
    for (int b=0;b<3;++b) {
        const auto delayed=delays_[b].Process(out[b*2],out[b*2+1],settings_.delayMs[b].load());
        out[b*2]=delayed[0];out[b*2+1]=delayed[1];
        const float target = mute[b] ? 0.0f : Linear(std::clamp(db[b],-12.0f,0.0f));
        gains_[b] = smooth_*gains_[b] + (1-smooth_)*target;
        out[b*2] *= gains_[b]; out[b*2+1] *= gains_[b];
    }
    limiter_.Process(out);
    detectOutputClip(out);
    return out;
}
