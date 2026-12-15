#include "LiveDSP.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>

int main() {
    constexpr unsigned rate = 48000;
    std::vector<float> input(rate);
    for (size_t i=0; i<input.size(); ++i)
        input[i]=static_cast<float>(.4*std::sin(.013*i)+.1*std::cos(.61*i));

    DSPSettings s;
    s.bands=0;
    EQConfig eq;
    eq.enabled=true;
    eq.preampDb=-3;
    for (auto& band:eq.bands) band.enabled=false;
    s.equalizer.Set(eq);
    auto profile=std::make_shared<Fir::Profile>();
    profile->rate=rate;
    for (auto& taps:profile->taps) taps={1,-1};
    s.firProfile=profile;
    LiveDSP precision(s,rate);
    double internal=0, rendered=0;
    const double gain=std::pow(10.,-3./20);
    for (size_t i=0;i<input.size();++i) {
        const double y=precision.Process(input[i],input[i])[0];
        if (i<=Fir::Convolver::Block) continue;
        const auto n=i-Fir::Convolver::Block;
        const double ref=(double(input[n])-input[n-1])*gain;
        internal+=(y-ref)*(y-ref);
        const double err=static_cast<float>(y)-ref;
        rendered+=err*err;
    }
    const auto count=input.size()-Fir::Convolver::Block-1;
    std::cout<<"RMS internal "<<std::sqrt(internal/count)<<" rendered "<<std::sqrt(rendered/count)<<'\n';

    s.bands=3; s.subMono=true; s.tiltDb=1.5f;
    s.protection.limiter=true; s.protection.subsonic=true;
    s.loudness.enabled=true; s.loudness.available=true; s.loudness.volumeDb=-40;
    s.delayMs[0]=.125f; s.delayMs[1]=.07f;
    for (auto& band:eq.bands) { band.enabled=true; band.gainDb=1; }
    s.equalizer.Set(eq);
    for (int length:{0,4096}) {
        auto fir=std::make_shared<Fir::Profile>();
        fir->rate=rate;
        for (auto& taps:fir->taps) {
            taps.resize(length);
            for(int i=0;i<length;++i) taps[i]=i==0?.9:.00001;
        }
        s.firProfile=length?fir:nullptr;
        LiveDSP dsp(s,rate);
        double checksum=0;
        std::array<double,9> times{};
        for (int run=-1;run<9;++run) {
            const auto start=std::chrono::steady_clock::now();
            for (int repeat=0;repeat<3;++repeat)
                for (float x:input)
                    for (auto y:dsp.Process(x,-.5f*x)) checksum+=std::abs(static_cast<float>(y));
            const auto elapsed=std::chrono::steady_clock::now()-start;
            if(run>=0) times[run]=std::chrono::duration<double,std::nano>(elapsed).count()/(3*rate);
        }
        std::sort(times.begin(),times.end());
        std::cout<<length<<" taps median ns/frame "<<times[4]<<" checksum "<<checksum<<'\n';
    }
}
