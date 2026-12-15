#include "Localization.h"
#include "ParametricEQ.h"
#include "LiveDSP.h"
#include "OutputRouting.h"
#include <cmath>
#include <cstdlib>
#include <new>
#include <thread>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>

void Check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
double Response(EQType type, double gain, double hz, double rate = 48000) {
    EQConfig c; c.enabled = true;
    for (auto& b : c.bands) b.enabled = false;
    c.bands[0] = {true, type, 1000, gain, 0.7071067811865476};
    ParametricEQ eq; eq.Configure(rate, c);
    double inputEnergy = 0, outputEnergy = 0;
    for (int i = 0; i < static_cast<int>(rate); ++i) {
        const float x = static_cast<float>(0.1 * std::sin(2 * std::numbers::pi * hz * i / rate));
        auto y = eq.Process(x, 0);
        Check(y[1] == 0, "Stereo state leaked between channels");
        if (i > rate / 2) { inputEnergy += x*x; outputEnergy += y[0]*y[0]; }
    }
    return 10 * std::log10(outputEnergy / inputEnergy);
}
namespace {
thread_local bool counting = false;
thread_local size_t allocations = 0;
}
void* operator new(size_t n) {
    if (counting) ++allocations;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

void TestPrecisionAndUpdates() {
    DSPSettings s;
    s.bands = 0;
    s.spectrum.enabled = true;
    LiveDSP full(s,48000);
    constexpr double x = .5 + 0x1p-36;
    Check(full.Process(x,-x)[0] == x, "Analyzer or bypass rounded to float");
    ChannelDelay delay(48000,.01);
    Check(std::abs(delay.Process(x,-x,.01)[0] - .52*x) < 1e-15, "Delay precision");

    EQConfig a,b;
    a.enabled = b.enabled = true;
    a.preampDb = -3;
    b.bands.back().gainDb = 2;
    s.equalizer.Set(a);
    std::jthread writer([&] {
        for (int i=0;i<20000;++i) s.equalizer.Set(i%2 ? b : a);
    });
    for (int i=0;i<20000;++i) {
        const auto snapshot = s.equalizer.AudioSnapshot();
        Check(snapshot==a || snapshot==b, "Torn EQ snapshot");
    }
    writer.join();
    Check(s.equalizer.AudioSnapshot()==b, "Lost final EQ update");

    auto fir=std::make_shared<Fir::Profile>();
    fir->rate=48000;
    for (auto& taps:fir->taps) taps={1,-.5};
    s.firProfile=fir;
    s.bands=3;
    LiveDSP dsp(s,48000);
    s.equalizer.Set(a);
    s.frequency=3200;
    s.delayMs[0]=.07;
    s.tiltDb=1.2;
    s.loudness.enabled=true;
    s.loudness.available=true;
    s.loudness.volumeDb=-50;
    s.protection.subsonic=true;
    s.protection.limiter=true;
    counting=true;
    for (int i=0;i<12000;++i) {
        if (i==6000) s.firEnabled=false;
        dsp.Process(x,-x);
    }
    counting=false;
    Check(allocations==0, "Allocation in LiveDSP::Process");
}

int main() {
    try {
        TestPrecisionAndUpdates();
        Check(AdaptOutputRouting({3, {0, 2, 3}}, 4) == OutputRouting{2, {0, 2, 1}},
            "7.1 to quad conversion failed");
        Check(AdaptOutputRouting({2, {1, 2, 0}}, 4) == OutputRouting{2, {1, 2, 0}},
            "Valid wiring was changed");
        Check(AdaptOutputRouting({3, {3, 2, 0}}, 4) == OutputRouting{2, {1, 2, 0}},
            "Repair stole an existing route");
        Check(AdaptOutputRouting({3, {0, 0, 1}}, 8) == OutputRouting{3, {0, 2, 1}},
            "Duplicate route was not repaired");
        TestPrecisionAndUpdates();
        Check(AdaptOutputRouting({3, {0, 2, 3}}, 2) == OutputRouting{3, {0, 2, 3}},
            "Unsupported endpoint changed configuration");
        for (unsigned channels : {4u, 8u})
            for (int bands : {2, 3, TwoAndHalfWay})
                for (int high = -1; high <= 4; ++high)
                    for (int mid = -1; mid <= 4; ++mid)
                        for (int low = -1; low <= 4; ++low) {
                            const auto c = AdaptOutputRouting({bands, {high, mid, low}}, channels);
                            Check(AdaptOutputRouting(c, channels) == c, "Routing adaptation is not idempotent");
                            const int limit = channels == 4 ? 2 : 4;
                            Check(c.routes[0] >= -1 && c.routes[0] < limit && c.routes[2] >= -1 &&
                                c.routes[2] < limit && (c.routes[0]<0 || c.routes[0] != c.routes[2]), "Invalid HIGH/LOW routes");
                            if (HasMidOutput(c.bands))
                                Check(c.routes[1] >= -1 && c.routes[1] < limit && (c.routes[1]<0 || (c.routes[1] != c.routes[0] &&
                                    c.routes[1] != c.routes[2])), "Invalid MID route");
                        }
        EQConfig preset; std::string error;
        std::istringstream source("\xEF\xBB\xBF# AutoEQ example\r\nPreamp: -4.8 dB\r\n"
            "Filter 1: ON LSC Fc 105 Hz Gain 5.8 dB Q 0.70\r\n"
            "Filter 2: ON PK Fc 87 Hz Gain -2.8 dB Q 0.33\n"
            "Filter 6: ON HSC Fc 10000 Hz Gain -5.8 dB Q 0.70\n"
            "Filter 10: OFF PK Fc 927 Hz Gain -0.9 dB Q 6.00 # disabled\n");
        Check(ParseAutoEQ(source, preset, error), "AutoEQ import failed");
        Check(preset.enabled && preset.preampDb == -4.8 && preset.bands[0].type == EQType::LowShelf &&
            preset.bands[5].type == EQType::HighShelf && !preset.bands[2].enabled && !preset.bands[9].enabled,
            "AutoEQ parameters mismatch");
        EQConfig roundtrip; std::istringstream serialized(SerializeAutoEQ(preset));
        Check(ParseAutoEQ(serialized, roundtrip, error) && roundtrip == preset, "Preset roundtrip changed values");
        const char* invalid[] = {"", "Preamp: -5 dB", "GraphicEQ: 20 -2; 100 3", "Preamp: nan dB\nFilter 1: ON PK Fc 100 Hz Gain 0 dB Q 1",
            "Filter 11: ON PK Fc 100 Hz Gain 0 dB Q 1", "Filter 0: ON PK Fc 100 Hz Gain 0 dB Q 1",
            "Filter 1: ON PK Fc 100 Hz Gain 0 dB Q 1\nFilter 1: ON PK Fc 200 Hz Gain 0 dB Q 1",
            "Filter 1: ON PK Fc 100 Hz Gain 0 dB Q 0", "Filter 1: ON PK Fc 100 Hz Gain 99 dB Q 1",
            "Filter 1: ON PK Fc 1e999 Hz Gain 0 dB Q 1", "Filter 1: ON HP Fc 100 Hz Gain 0 dB Q 1",
            "Filter 1: ON PK Fc 100 Hz Gain 0 dB Q 1\nChannel: L"};
        for (auto text : invalid) {
            std::istringstream in(text); EQConfig before = preset;
            Check(!ParseAutoEQ(in, preset, error) && !error.empty() && preset == before, "Invalid preset was accepted or partially applied");
        }
        for (double rate : {44100., 48000., 96000.}) {
            for (auto type : {EQType::Peak, EQType::LowShelf, EQType::HighShelf}) {
                Biquad filter;
                filter.SetEqualizer(rate,1000,6,0.7071067811865476,static_cast<int>(type));
                for (double hz : {40.,1000.,10000.})
                    Check(std::abs(20*std::log10(filter.Magnitude(rate,hz))-Response(type,6,hz,rate))<0.02,
                        "Displayed frequency response differs from DSP output");
            }
            Check(std::abs(Response(EQType::Peak, 6, 1000, rate) - 6) < 0.01, "Peak center gain incorrect");
            Check(std::abs(Response(EQType::Peak, -9, 1000, rate) + 9) < 0.01, "Peak cut incorrect");
            Check(std::abs(Response(EQType::LowShelf, 6, 40, rate) - 6) < 0.02, "Low shelf gain incorrect");
            Check(std::abs(Response(EQType::LowShelf, 6, 10000, rate)) < 0.02, "Low shelf changed treble");
            Check(std::abs(Response(EQType::HighShelf, -6, 10000, rate) + 6) < 0.02, "High shelf gain incorrect");
            Check(std::abs(Response(EQType::HighShelf, -6, 40, rate)) < 0.02, "High shelf changed bass");
        }
        ParametricEQ eq;
        EQConfig c; c.preampDb = -12; eq.Configure(48000, c);
        Check(eq.Process(0.25f, -0.5f) == std::array<double,2>{0.25f, -0.5f}, "Bypass changed input");
        c.enabled = true; eq.Configure(48000, c);
        Check(std::abs(eq.Process(1, 0)[0] - std::pow(10., -12./20)) < 1e-14, "Preamp incorrect");
        for (auto& b : c.bands) b = {true, EQType::Peak, 24000, -18, 30};
        eq.Configure(32000, c);
        for (int i = 0; i < 32000; ++i) {
            auto out = eq.Process(i == 0 ? 1.f : 0.f, 0);
            Check(std::isfinite(out[0]) && std::abs(out[0]) < 2, "Nyquist clamp unstable");
        }
        EQSettings settings; LiveEQ live(settings, 48000);
        c = EQConfig{}; c.enabled = true; c.preampDb = -6; settings.Set(c);
        double previous = 1;
        for (int i = 0; i < 3000; ++i) {
            auto out = live.Process(1, -1);
            Check(std::abs(out[0] - previous) < 0.002 && out[0] == -out[1], "Live EQ transition discontinuity");
            previous = out[0];
        }
        Check(std::abs(previous - std::pow(10., -6./20)) < 1e-6, "Live update not applied");
        c.enabled = false; settings.Set(c);
        for (int i = 0; i < 3000; ++i) previous = live.Process(1, 0)[0];
        Check(previous == 1, "Live bypass not applied");
        DSPSettings a, b; a.equalizer.Set(c); c.enabled = true; b.equalizer.Set(c);
        LiveDSP dry(a, 48000), wet(b, 48000);
        for (int i = 0; i < 4000; ++i) {
            const float x = static_cast<float>(0.1 * std::sin(i * 0.1));
            const auto d = dry.Process(x, -x), w = wet.Process(x, -x);
            for (int ch = 0; ch < 6; ++ch)
                Check(std::abs(w[ch] - d[ch] * std::pow(10., -6./20)) < 1e-6, "EQ not integrated before crossover");
        }
        // Calibrated stereo spectrum and stream resets at supported rates.
        for(unsigned rate : {44100u,48000u,96000u,192000u}) {
            SpectrumTransport transport;transport.enabled=true;transport.BeginStream(rate);
            auto analyzer=std::make_unique<SpectrumAnalyzer>();
            size_t n=8192;while(n<32768 && double(n)/rate<0.16)n*=2;
            const double hz=double(rate)*128/n;
            for(size_t i=0;i<n;++i) {
                const float x=static_cast<float>(0.5*std::sin(2*3.141592653589793*128*i/n));
                transport.Push(x,-x);
            }
            Check(analyzer->Update(transport),"FFT did not produce a frame");
            Check(std::abs(10*std::log10(analyzer->PowerAt(hz))+6.020599913)<0.001,
                "FFT calibration or opposite-phase stereo incorrect");
            transport.BeginStream(rate);transport.Push(0,0);
            Check(!analyzer->Update(transport) && !analyzer->Ready(),"FFT retained previous stream");
            for(size_t i=1;i<n;++i)transport.Push(0,0);
            Check(analyzer->Update(transport) && analyzer->PowerAt(hz)==0,"FFT silence incorrect");
            for(unsigned i=0;i<SpectrumTransport::Capacity+10;++i)transport.Push(1,1);
            Check(!analyzer->Update(transport) && !analyzer->Ready(),"FFT overflow did not clear stale data");
            for(size_t i=0;i<n;++i)transport.Push(0,0);
            Check(analyzer->Update(transport),"FFT did not recover after overflow");
        }
        // Tap must include PEQ/preamp but exclude crossover mutes.
        auto spectrumLevel=[](bool enabled,double preamp,double gain) {
            DSPSettings state;EQConfig config;config.enabled=enabled;config.preampDb=preamp;
            for(auto& band:config.bands)band.enabled=false;
            config.bands[0]={true,EQType::Peak,750,gain,1};state.equalizer.Set(config);
            state.lowMute=true;state.highMute=true;state.midMute=true;state.spectrum.enabled=true;
            LiveDSP dsp(state,48000);auto analyzer=std::make_unique<SpectrumAnalyzer>();
            for(int i=0;i<24576;++i) {
                const float x=static_cast<float>(0.25*std::sin(2*3.141592653589793*750*i/48000));
                dsp.Process(x,-x);
            }
            Check(analyzer->Update(state.spectrum),"Post-PEQ tap missing");
            return 10*std::log10(analyzer->PowerAt(750));
        };
        const auto bypassLevel=spectrumLevel(false,-6,9);
        Check(std::abs(bypassLevel+12.041199826)<0.001,"Bypass FFT level incorrect");
        Check(std::abs(spectrumLevel(true,-6,0)-bypassLevel+6)<0.01,"FFT missing preamp");
        Check(std::abs(spectrumLevel(true,0,9)-bypassLevel-9)<0.01,"FFT missing PEQ response");
        // 2.5-way: LOW matches 3-way; MID/HIGH form a full-range 2-way pair.
        for (int slope : {12,24,36,48}) {
            DSPProcessor half, three, upper;
            half.Configure(48000,300,2400,TwoAndHalfWay,slope);
            three.Configure(48000,300,2400,3,slope);
            upper.Configure(48000,300,2400,2,slope);
            Check(half.Magnitudes(48000,30)[1] > .99,"2.5-way MID loses bass");
            Check(three.Magnitudes(48000,30)[1] < .02,"3-way MID high-pass regressed");
            for(int i=0;i<24000;++i) {
                const float x=float(.3*std::sin(i*.013)+.2*std::sin(i*.7));
                const auto a=half.Process(x,-.5f*x);
                const auto b=three.Process(x,-.5f*x);
                const auto c=upper.Process(x,-.5f*x);
                for(int channel=0;channel<2;++channel) {
                    Check(a[channel]==b[channel],"2.5-way LOW changed");
                    Check(a[2+channel]==c[channel],"2.5-way MID is not low-pass only");
                    Check(a[4+channel]==c[4+channel],"2.5-way HIGH phase/filter incorrect");
                }
            }
        }
        // Independent slopes: the helper woofer must not affect the main pair.
        for(int lowSlope:{12,24,36,48}) for(int highSlope:{12,24,36,48}) {
            DSPProcessor half, lowReference, highReference, three;
            half.Configure(48000,300,2400,TwoAndHalfWay,highSlope,lowSlope);
            lowReference.Configure(48000,300,2400,3,lowSlope);
            highReference.Configure(48000,300,2400,2,highSlope);
            three.Configure(48000,300,2400,3,highSlope,lowSlope);
            for(int i=0;i<4000;++i) {
                const float x=float(.3*std::sin(i*.013)+.2*std::sin(i*.7));
                const auto a=half.Process(x,-x), b=lowReference.Process(x,-x), c=highReference.Process(x,-x);
                const auto d=three.Process(x,-x);
                for(int channel=0;channel<2;++channel) {
                    Check(a[channel]==b[channel],"Independent LOW slope incorrect");
                    Check(a[channel+2]==c[channel],"LOW slope affects 2.5-way main woofer");
                    Check(a[channel+4]==c[channel+4],"LOW slope affects 2.5-way tweeter");
                    Check(d[channel+4]==((lowSlope%24==12)?-c[channel+4]:c[channel+4]),
                        "Independent 3-way polarity incorrect");
                }
            }
            for(double hz:{30.,300.,750.,2400.,9600.}) {
                const auto a=half.Magnitudes(48000,hz),b=lowReference.Magnitudes(48000,hz),c=highReference.Magnitudes(48000,hz);
                Check(a[0]==b[0] && a[1]==c[0] && a[2]==c[2],"Independent slope graph incorrect");
            }
        }
        for(int slope:{12,24,36,48}) {
            for(double rate:{48000.,192000.}) {
                DSPProcessor crossover;crossover.Configure(rate,300,2400,2,slope);
                const auto center=crossover.Magnitudes(rate,2400);
                Check(std::abs(center[0]-0.5)<1e-8 && std::abs(center[2]-center[0])<1e-8,
                    "Linkwitz-Riley crossover must be -6 dB at cutoff");
                const auto stop=crossover.Magnitudes(rate,9600);
                Check(20*std::log10(stop[0]) < -slope*1.8,"Crossover slope too shallow");
                for(int bands:{2,3,TwoAndHalfWay}) {
                    crossover.Configure(rate,300,2400,bands,slope);
                    const double hz=750;double energy[3]{},inputEnergy=0;
                    for(int i=0;i<static_cast<int>(rate/2);++i) {
                        const float x=static_cast<float>(0.2*std::sin(2*3.141592653589793*hz*i/rate));
                        const auto out=crossover.Process(x,x);
                        if(i>=static_cast<int>(rate/4)) {
                            inputEnergy+=x*x;
                            for(int band=0;band<3;++band)energy[band]+=out[2*band]*out[2*band];
                        }
                    }
                    const auto expected=crossover.Magnitudes(rate,hz);
                    for(int band=0;band<3;++band)
                        Check(std::abs(std::sqrt(energy[band]/inputEnergy)-expected[band])<0.001,
                            "Crossover graph differs from processed output");
                }
            }
        }
        for(int mode:{2,3,TwoAndHalfWay}) for(bool mono:{false,true}) for(bool low:{false,true}) {
            DSPSettings state;state.bands=mode;state.subMono=mono;LiveDSP dsp(state,48000);
            double previous=0;
            for(int i=0;i<24000;++i) {
                if(i==8000)(low?state.lowCrossoverSlope:state.crossoverSlope)=48;
                if(i==16000)(low?state.lowCrossoverSlope:state.crossoverSlope)=12;
                const auto out=dsp.Process(0.2f,0.2f);
                for(double sample:out)Check(std::isfinite(sample),"Slope transition is non-finite");
                Check(std::abs(out[0]-previous)<0.01,"Slope transition discontinuity");previous=out[0];
            }
        }
        Check(I18n::ValidateCatalog(),"Localization catalog contains missing or duplicate entries");
        for(const auto& language:I18n::Languages) {
            I18n::Select(language.code);
            Check(!I18n::Text(L"Start DSP").empty(),"Missing translation");
            Check(I18n::Text(L"CABLE Output (VB-Audio Virtual Cable)")==L"CABLE Output (VB-Audio Virtual Cable)","Device name translated");
            Check(I18n::Text(L"AUDIO ENGINE RUNNING - 192000 Hz / Float32").find(L"192000 Hz / Float32")!=std::wstring::npos,"Dynamic status lost format");
        }
        I18n::Select(L"invalid");Check(I18n::Current()==0,"Unknown locale lacks English fallback");
        {
            EQConfig limits;limits.enabled=true;limits.bands[0].gainDb=18;
            Check(ValidateEQ(limits,error),"PEQ +18 rejected");
            limits.bands[0].gainDb=-18;Check(ValidateEQ(limits,error),"PEQ -18 rejected");
            limits.bands[0].gainDb=18.1;Check(!ValidateEQ(limits,error),"PEQ limit not enforced");
            std::istringstream saved("Filter 1: ON PK Fc 100 Hz Gain -28 dB Q 1");
            Check(ParseAutoEQ(saved,limits,error,true) && limits.bands[0].gainDb==-18,"Old settings did not migrate");
        }
        {
            LoudnessSettings state;state.enabled=true;state.available=true;state.referenceDb=-20;state.volumeDb=-20;state.strength=1;
            Check(LoudnessAmount(state)==0,"Loudness active at reference");
            state.volumeDb=-40;Check(LoudnessAmount(state)==0.5,"Loudness level mapping incorrect");
            state.volumeDb=-100;Check(LoudnessAmount(state)==1,"Loudness exceeds limit");
            state.available=false;Check(LoudnessAmount(state)==0,"Missing endpoint must bypass loudness");
            state.available=true;state.volumeDb=-60;
            Loudness loudness(state,48000);double previous=0;
            for(int i=0;i<48000;++i){
                const auto y=loudness.Process(0.25f,-0.25f);
                Check(std::isfinite(y[0]) && std::abs(y[0]+y[1])<1e-7,"Loudness stereo/finite failure");
                if(i>0)Check(std::abs(y[0]-previous)<0.002,"Loudness transition discontinuity");previous=y[0];
            }
            Check(std::abs(previous-0.25*std::pow(10.,-4./20))<0.001,"Bass/trim compensation incorrect");
            state.enabled=false;
            for(int i=0;i<48000;++i)previous=loudness.Process(0.25f,0)[0];
            Check(std::abs(previous-0.25)<1e-6,"Loudness bypass failed");
        }
        {
            DSPSettings state;state.bands=0;
            LiveDSP dsp(state,48000);
            dsp.Process(.5f,-.5f);
            Check(!state.outputClipped.load(),"Quiet output triggered CLIP");
            dsp.Process(0,-1.01f);dsp.Process(0,0);
            Check(state.outputClipped.exchange(false),"Short right-channel overload was not latched");
            dsp.Process(1.f,0);
            Check(state.outputClipped.exchange(false),"Full-scale peak was not detected");
            state.protection.limiter=true;
            dsp.Process(4,-4);
            Check(!state.outputClipped.load(),"CLIP ignored the output limiter");
            state.protection.limiter=false;
            EQConfig eq;eq.enabled=true;eq.preampDb=6;
            for(auto& band:eq.bands)band.enabled=false;
            state.equalizer.Set(eq);
            LiveDSP boosted(state,48000);boosted.Process(.8f,0);
            Check(state.outputClipped.load(),"Post-PEQ overload was not detected");
            state.bands=TwoAndHalfWay;state.lowRoute=-1;state.midRoute=-1;state.highRoute=-1;
            LiveDSP disconnected(state,48000);
            for(int i=0;i<5000;++i)disconnected.Process(4,4);
            Check(!state.outputClipped.load(),"Disconnected outputs triggered CLIP");
        }
        for(double rate:{48000.,192000.}) {
            for(float strength:{0.f,.5f,1.f}) {
                LoudnessSettings state;state.enabled=true;state.available=true;
                state.volumeDb=-60;state.referenceDb=-20;state.strength=strength;
                Loudness::Response response;response.Configure(rate,LoudnessAmount(state));
                for(double hz:{60.,1000.,8000.}) {
                    Loudness audio(state,rate);double input=0,output=0;
                    for(int i=0;i<static_cast<int>(rate*.6);++i) {
                        const float x=static_cast<float>(.1*std::sin(2*std::numbers::pi*hz*i/rate));
                        const auto y=audio.Process(x,x);
                        if(i>rate*.4){input+=x*x;output+=y[0]*y[0];}
                    }
                    Check(std::abs(std::sqrt(output/input)-response.Magnitude(rate,hz))<.001,
                        "Loudness graph differs from settled audio response");
                }
            }
        }
        for(double rate:{44100.,48000.,96000.,192000.}) {
            for(double ms:{0.,0.01,1.,10.}) {
                ChannelDelay delay(rate,ms);const double samples=rate*ms/1000;
                const int whole=static_cast<int>(samples);const double fraction=samples-whole;
                for(int i=0;i<static_cast<int>(rate*.012)+4;++i) {
                    const auto y=delay.Process(i==0?1.f:0.f,i==0?-0.5f:0.f,ms);
                    const double expected=(i==whole?1-fraction:0)+(i==whole+1?fraction:0);
                    Check(std::abs(y[0]-expected)<1e-6 && std::abs(y[1]+expected*.5)<1e-6,
                        "Channel delay impulse timing/stereo incorrect");
                }
            }
            ChannelDelay changing(rate);
            for(int i=0;i<static_cast<int>(rate*.1);++i)changing.Process(0.2f,0.2f,0);
            for(int i=0;i<static_cast<int>(rate*.1);++i) {
                const auto y=changing.Process(0.2f,0.2f,10);
                Check(std::isfinite(y[0]) && std::abs(y[0]-.2f)<1e-6,"Delay transition altered DC level");
            }
        }
        Check(AdaptOutputRouting({2,{-1,2,-1}},4)==OutputRouting{2,{-1,2,-1}},"Disconnected routes were restored");
        Check(AdaptOutputRouting({0,{0,2,3}},4).bands==0,"OFF mode was changed");
        {
            DSPSettings full;full.bands=0;full.lowMute=true;full.highMute=true;full.delayMs[0]=10;
            LiveDSP dsp(full,48000);
            for(int i=0;i<1000;++i){
                const float l=static_cast<float>(.1*std::sin(i*.2)),r=-l*.5f;
                const auto out=dsp.Process(l,r);
                for(int band=0;band<3;++band)Check(std::abs(out[band*2]-l)<1e-7 && std::abs(out[band*2+1]-r)<1e-7,
                    "OFF mode is not unfiltered stereo");
            }
        }
        for(double rate:{44100.,48000.,96000.,192000.}) {
            ProtectionSettings state;state.subsonic=true;state.cutoff=20;
            for(double hz:{5.,20.,200.}) {
                Subsonic filter(state,rate);double energy=0,input=0;
                for(int i=0;i<static_cast<int>(rate);++i) {
                    const float x=static_cast<float>(.25*std::sin(2*std::numbers::pi*hz*i/rate));
                    const auto y=filter.Process(x,-x*.5f);
                    Check(std::isfinite(y[0]) && std::abs(y[1]+y[0]*.5f)<1e-6,"Subsonic stereo mismatch");
                    if(i>rate*.5){energy+=y[0]*y[0];input+=x*x;}
                }
                const double db=10*std::log10(energy/input);
                if(hz==5)Check(db < -45,"Subsonic does not reject infrasonic signal");
                if(hz==20)Check(std::abs(db+3.0103)<.1,"Subsonic cutoff incorrect");
                if(hz==200)Check(std::abs(db)<.01,"Subsonic attenuates passband");
            }
            state.limiter=true;state.ceilingDb=-1;
            OutputLimiter limiter(state,rate);
            for(int i=0;i<static_cast<int>(rate);++i) {
                const float x=i%1000==0?8.f:.1f;
                std::array<double,6> out{x,-x*.5f,x*.25f,0,0,0};limiter.Process(out);
                Check(std::abs(out[0])<=std::pow(10.f,-1.f/20)+1e-6,"Limiter exceeded ceiling");
                Check(std::abs(out[1]+out[0]*.5f)<1e-6 && std::abs(out[2]-out[0]*.25f)<1e-6,"Limiter changed channel balance");
            }
            std::array<double,6> quiet{};
            for(int i=0;i<static_cast<int>(rate);++i){quiet={.1f,0,0,0,0,0};limiter.Process(quiet);}
            Check(std::abs(quiet[0]-.1f)<.0001,"Limiter did not release");
            DSPSettings full;full.bands=0;full.protection.limiter=true;
            LiveDSP dsp(full,rate);const auto out=dsp.Process(4,-2);
            Check(out[0]<=.892f && out[0]==out[2] && out[2]==out[4],"OFF mode bypasses limiter");
        }
        for(double rate:{44100.,48000.,88200.,96000.,176400.,192000.}) {
            for(float amount:{-3.f,-1.5f,0.f,1.5f,3.f}) {
                Check(std::abs(TiltFilter::Magnitude(rate,1000,amount)-1)<1e-10,"Tilt pivot moved from 0 dB");
                for(int point=0;point<=300;++point) {
                    const double hz=20*std::pow(1000.,point/300.);
                    const double actual=20*std::log10(TiltFilter::Magnitude(rate,hz,amount));
                    const double x=std::log10(hz/1000);
                    const double target=amount*x/std::pow(1+std::pow(x,8),.125);
                    Check(std::abs(actual-target)<.03,"Tilt deviates from soft-limited target");
                    Check(std::abs(actual)<=std::abs(amount)+.03,"Tilt exceeds edge limit");
                    if(hz>=300 && hz<=3000)Check(std::abs(actual-amount*x)<.03,"Tilt central slope is not straight");
                }
                for(double hz:{0.,rate*.5}) {
                    const double gain=TiltFilter::Magnitude(rate,hz,amount);
                    Check(std::isfinite(gain) && gain>.1 && gain<10,"Tilt edge gain unbounded");
                    Check(std::abs(20*std::log10(gain))<=std::abs(amount)+.03,"Tilt DC/Nyquist exceeds edge limit");
                }
                for(double hz:{100.,1000.,10000.}) {
                    std::atomic<double> setting{amount};TiltFilter filter(setting,rate);
                    double input=0,output=0;
                    for(int i=0;i<static_cast<int>(rate*.2);++i) {
                        const float x=static_cast<float>(.1*std::sin(2*std::numbers::pi*hz*i/rate));
                        const auto y=filter.Process(x,-x*.5f);
                        Check(std::abs(y[1]+y[0]*.5f)<1e-7,"Tilt changed stereo balance");
                        if(i>rate*.1){input+=x*x;output+=y[0]*y[0];}
                    }
                    Check(std::abs(std::sqrt(output/input)-TiltFilter::Magnitude(rate,hz,amount))<.001,"Tilt audio and graph disagree");
                }
            }
            std::atomic<double> amount{0};TiltFilter filter(amount,rate);double previous=.1f;
            for(int i=0;i<static_cast<int>(rate*.2);++i) {
                if(i==100)amount=-3;if(i==static_cast<int>(rate*.1))amount=3;
                const double y=filter.Process(.1f,0)[0];
                Check(std::isfinite(y) && std::abs(y-previous)<.002,"Tilt automation discontinuity");previous=y;
            }
        }
        for(double rate:{44100.,48000.,96000.,192000.}) {
            for(int slope:{12,24,36,48}) for(int lowSlope:{12,24,36,48}) {
                DSPSettings stereo,mono;stereo.bands=3;mono.bands=3;mono.subMono=true;
                stereo.crossoverSlope=slope;mono.crossoverSlope=slope;
                stereo.lowCrossoverSlope=lowSlope;mono.lowCrossoverSlope=lowSlope;
                stereo.delayMs[0]=.1f;mono.delayMs[0]=.1f;
                stereo.lowGainDb=-3;mono.lowGainDb=-3;
                LiveDSP reference(stereo,rate),sub(mono,rate);
                for(int i=0;i<static_cast<int>(rate*.1);++i) {
                    const float l=static_cast<float>(.2*std::sin(i*.017));
                    const float r=static_cast<float>(.1*std::cos(i*.031));
                    const auto a=reference.Process(l,r),b=sub.Process(l,r);
                    Check(b[0]==b[1],"Sub LOW is not mono");
                    Check(std::abs(b[0]-(a[0]*.5f+a[1]*.5f))<1e-6,"Sub summation gain or delay incorrect");
                    for(int c=2;c<6;++c)Check(a[c]==b[c],"Sub mode changed MID/HIGH stereo");
                }
            }
            DSPSettings setting;setting.bands=3;setting.subMono=true;LiveDSP sub(setting,rate);
            for(int i=0;i<1000;++i){
                const float x=static_cast<float>(.1*std::sin(i*.01));const auto out=sub.Process(x,-x);
                Check(std::abs(out[0])<1e-7 && std::abs(out[1])<1e-7,"Sub failed to cancel opposite-phase channels");
            }
        }
        {
            DSPSettings settings;settings.bands=0;
            auto profile=std::make_shared<Fir::Profile>();profile->rate=48000;
            profile->taps[0]={.5};profile->taps[1]={.25};settings.firProfile=profile;
            LiveDSP dsp(settings,48000);
            for(size_t i=0;i<1024;++i) {
                const auto out=dsp.Process(i==0?.2f:0.f,i==0?-.4f:0.f);
                for(int pair=0;pair<3;++pair) {
                    Check(std::abs(out[2*pair]-(i==Fir::Convolver::Block?.1f:0.f))<1e-6,"LiveDSP FIR left path failed");
                    Check(std::abs(out[2*pair+1]-(i==Fir::Convolver::Block?-.1f:0.f))<1e-6,"LiveDSP FIR right path failed");
                }
            }
        }
        std::cout << "All equalizer tests passed\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
