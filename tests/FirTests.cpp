#include "FirConvolver.h"
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

void Check(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}
template<class Fn> void Reject(Fn fn) {bool rejected=false;try{fn();}catch(const std::exception&){rejected=true;}Check(rejected,"Invalid input accepted");}
void Write(const std::filesystem::path& path,const std::vector<float>& data,unsigned channels=1,unsigned encoding=3,unsigned bits=32) {
    std::ofstream f(path,std::ios::binary);
    auto word=[&](uint32_t x,unsigned count){for(unsigned i=0;i<count;++i)f.put(static_cast<char>(x>>(8*i)));};
    const auto size=static_cast<uint32_t>(data.size()*bits/8);
    f.write("RIFF",4);word(36+size+(size&1),4);f.write("WAVEfmt ",8);word(16,4);
    word(encoding,2);word(channels,2);word(48000,4);word(48000*channels*bits/8,4);
    word(channels*bits/8,2);word(bits,2);f.write("data",4);word(size,4);
    for(float x:data) {
        if(encoding==3)word(std::bit_cast<uint32_t>(x),4);
        else word(static_cast<uint32_t>(static_cast<int64_t>(x*std::pow(2.,bits-1))),bits/8);
    }
    if(size&1)f.put(0);
}
int main() {
    const auto path=std::filesystem::current_path()/"fir-test-impulse.wav";
    try {
        Fir::Convolver bypass(nullptr,48000);Check(bypass.Process(.2f,-.4f)==std::array<float,2>{.2f,-.4f},"Bypass changed audio");
        auto p=std::make_shared<Fir::Profile>();p->rate=48000;
        std::mt19937 rng(42);std::uniform_real_distribution<double> random(-.1,.1);
        for(auto& taps:p->taps){taps.resize(1301);for(auto& x:taps)x=random(rng);}
        Fir::Convolver convolver(p,48000);
        std::array<std::vector<float>,2> input;
        for(auto& channel:input){channel.resize(6200);for(size_t i=0;i<4000;++i)channel[i]=static_cast<float>(random(rng));}
        for(size_t n=0;n<input[0].size();++n) {
            const auto actual=convolver.Process(input[0][n],input[1][n]);
            for(size_t c=0;c<2;++c) {
                double expected=0;
                if(n>=Fir::Convolver::Block) {
                    const size_t t=n-Fir::Convolver::Block;
                    for(size_t k=0;k<p->taps[c].size() && k<=t;++k)expected+=p->taps[c][k]*input[c][t-k];
                }
                Check(std::abs(actual[c]-expected)<1e-6,"Partitioned convolution differs from direct reference");
            }
        }
        Reject([&]{Fir::Convolver mismatch(p,192000);});
        // Delayed identity must remain identical through rapid toggle reversals.
        auto identity=std::make_shared<Fir::Profile>();identity->rate=48000;
        identity->taps[0].resize(901);identity->taps[0][900]=1;
        identity->taps[1].resize(901);identity->taps[1][700]=1;
        Fir::Convolver switching(identity,48000,false);
        std::vector<float> signal(9000);
        for(size_t i=0;i<signal.size();++i) {
            signal[i]=static_cast<float>(random(rng));
            const auto actual=switching.Process(signal[i],-signal[i],(i/317)%2!=0);
            const size_t delays[]={Fir::Convolver::Block+900,Fir::Convolver::Block+700};
            for(size_t c=0;c<2;++c) {
                const float expected=i>=delays[c]?signal[i-delays[c]]*(c?-1.f:1.f):0;
                Check(std::abs(actual[c]-expected)<1e-6,"Toggle changed aligned identity audio");
            }
        }
        // Keep a filtered reference running: re-enable must use its warm history.
        Fir::Convolver warm(p,48000,false),reference(p,48000);
        double mix=0;
        for(size_t i=0;i<input[0].size();++i) {
            const bool enabled=i>=2000 && i<4000;
            mix=enabled?std::min(1.,mix+1./1440):std::max(0.,mix-1./1440);
            const auto actual=warm.Process(input[0][i],input[1][i],enabled);
            const auto wet=reference.Process(input[0][i],input[1][i]);
            for(size_t c=0;c<2;++c) {
                const size_t delay=Fir::Convolver::Block+p->ImpulseDelay(c);
                const double dry=i>=delay?input[c][i-delay]:0;
                Check(std::abs(actual[c]-(dry*(1-mix)+wet[c]*mix))<1e-6,"Toggle fade or warm history incorrect");
            }
        }
        for(unsigned bits:{16u,24u,32u}) {
            Write(path,{.5f,-.25f,.125f},1,1,bits);
            const auto loaded=Fir::LoadWav(path,Fir::Mode::Correction);
            Check(loaded->taps[0]==loaded->taps[1],"Mono not duplicated");
            Check(std::abs(loaded->taps[0][1]+.25)<1e-7,"PCM decoding error");
        }
        Write(path,{.5f,.25f,0,-.125f},2);
        const auto stereo=Fir::LoadWav(path,Fir::Mode::Correction);
        Check(stereo->taps[0][0]==.5 && stereo->taps[1][0]==.25 && stereo->taps[1][1]==-.125,"Stereo decoding error");
        std::vector<float> delayed(1200);delayed[711]=.25f;
        Write(path,delayed);
        const auto flat=Fir::LoadWav(path,Fir::Mode::Measurement);
        for(double hz:{50.,100.,1000.,10000.,20000.})Check(std::abs(flat->Magnitude(hz)-1)<1e-7,"Flat measurement should give unity correction");
        // A known low-pass measurement must receive more HF correction than LF correction.
        std::vector<float> lowpass(2048);double x=.1;
        for(auto& sample:lowpass){sample=static_cast<float>(x);x*=.9;}
        Write(path,lowpass);
        const auto correction=Fir::LoadWav(path,Fir::Mode::Measurement);
        Check(correction->Magnitude(8000)>correction->Magnitude(100)*1.5,"Correction has wrong direction");
        for(double hz=30;hz<22000;hz*=1.08) {
            const double db=20*std::log10(correction->Magnitude(hz));
            Check(db<6.2 && db>-12.2,"Correction bounds exceeded");
        }
        Write(path,{0.f});Reject([&]{Fir::LoadWav(path,Fir::Mode::Correction);});
        Write(path,{std::numeric_limits<float>::quiet_NaN()});Reject([&]{Fir::LoadWav(path,Fir::Mode::Correction);});
        Write(path,{1.f});std::filesystem::resize_file(path,43);Reject([&]{Fir::LoadWav(path,Fir::Mode::Correction);});
        std::filesystem::remove(path);
        std::cout<<"FIR tests passed: direct reference, tail, stereo, PCM, float, correction, invalid files.\n";
        return 0;
    }catch(const std::exception& e){std::filesystem::remove(path);std::cerr<<e.what()<<'\n';return 1;}
}
