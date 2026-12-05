#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Stereo fractional delay; buffers allocated once, never from Process().
class ChannelDelay {
    std::vector<std::array<float,2>> buffer_;
    size_t write_=0;
    double rate_,active_=0,pending_=0;
    int fadeLength_,fade_=0;
    std::array<float,2> Read(double delay) const {
        const auto whole=static_cast<size_t>(delay);
        const float fraction=static_cast<float>(delay-whole);
        const auto a=(write_+buffer_.size()-whole)%buffer_.size();
        const auto b=(a+buffer_.size()-1)%buffer_.size();
        return {buffer_[a][0]*(1-fraction)+buffer_[b][0]*fraction,
                buffer_[a][1]*(1-fraction)+buffer_[b][1]*fraction};
    }
public:
    explicit ChannelDelay(double rate=48000,double milliseconds=0):
        buffer_(static_cast<size_t>(std::ceil(rate*.010))+2),rate_(rate),
        active_(std::clamp(milliseconds,0.0,10.0)*rate/1000),pending_(active_),
        fadeLength_(std::max(1,static_cast<int>(rate*.020))) {}
    std::array<float,2> Process(float left,float right,double milliseconds) {
        const double target=(std::isfinite(milliseconds)?std::clamp(milliseconds,0.0,10.0):0)*rate_/1000;
        if(!fade_ && std::abs(target-active_)>1e-8){pending_=target;fade_=fadeLength_;}
        buffer_[write_]={left,right};
        auto out=Read(active_);
        if(fade_) {
            const auto next=Read(pending_);
            const float t=static_cast<float>(fadeLength_-fade_+1)/fadeLength_;
            for(int c=0;c<2;++c)out[c]=out[c]*(1-t)+next[c]*t;
            if(--fade_==0)active_=pending_;
        }
        write_=(write_+1)%buffer_.size();return out;
    }
};
