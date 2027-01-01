#include "FirConvolver.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace Fir {
namespace {
using Complex=std::complex<double>;
constexpr size_t MaxTaps=131072;
// The streaming FFT always uses the same size. Prepare both directions when
// the first filter partition is built, before the audio loop starts.
std::vector<Complex> MakePhases(size_t size, bool inverse) {
    std::vector<Complex> phases(size - 1);
    for (size_t length = 2; length <= size; length *= 2) {
        const size_t half = length / 2;
        const auto step = std::polar(1.0, (inverse ? 2 : -2) * std::numbers::pi / length);
        Complex phase = 1;
        for (size_t j = 0; j < half; ++j) {
            phases[half - 1 + j] = phase;
            phase *= step;
        }
    }
    return phases;
}

void FFT(std::vector<Complex>& a, bool inverse=false) {
    const size_t n=a.size();
    constexpr size_t blockSize = 2 * Convolver::Block;
    static const auto forward = MakePhases(blockSize, false);
    static const auto backward = MakePhases(blockSize, true);
    // Other transform sizes occur only in offline measurement and plotting.
    std::vector<Complex> offline;
    if (n != blockSize) offline = MakePhases(n, inverse);
    const auto& phases = n == blockSize ? (inverse ? backward : forward) : offline;
    for(size_t i=1,j=0;i<n;++i) {
        size_t bit=n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;
        if(i<j)std::swap(a[i],a[j]);
    }
    for(size_t length=2;length<=n;length*=2) {
        const size_t half = length / 2;
        for (size_t base = 0; base < n; base += length) {
            for (size_t j = 0; j < half; ++j) {
                const auto x = a[base + j];
                const auto y = a[base + j + half] * phases[half - 1 + j];
                a[base + j] = x + y;
                a[base + j + half] = x - y;
            }
        }
    }
    if(inverse)for(auto& x:a)x/=static_cast<double>(n);
}
unsigned Read16(const std::vector<unsigned char>& b,size_t p) {
    return b.at(p)|(unsigned(b.at(p+1))<<8);
}
uint32_t Read32(const std::vector<unsigned char>& b,size_t p) {
    return Read16(b,p)|(uint32_t(Read16(b,p+2))<<16);
}
bool Tag(const std::vector<unsigned char>& b,size_t p,const char* tag) {
    return p+4<=b.size() && std::equal(b.begin()+p,b.begin()+p+4,tag);
}
std::vector<double> Correct(const std::vector<double>& impulse,unsigned rate) {
    // Zero-padding preserves the complete measurement, including arrival delay.
    const size_t n=std::bit_ceil(std::max(size_t(32768),impulse.size()*2));
    std::vector<Complex> spectrum(n);
    for(size_t i=0;i<impulse.size();++i)spectrum[i]=impulse[i];
    FFT(spectrum);
    std::vector<double> db(n/2+1),prefix(db.size()+1),smooth(db.size());
    for(size_t i=0;i<db.size();++i) {
        db[i]=20*std::log10(std::max(1e-12,std::abs(spectrum[i])));
        prefix[i+1]=prefix[i]+db[i];
    }
    // 1/6-octave smoothing of log magnitude; no phase inversion.
    const double ratio=std::pow(2.0,1.0/12);
    for(size_t i=0;i<db.size();++i) {
        const size_t lo=static_cast<size_t>(i/ratio);
        const size_t hi=std::min(db.size()-1,static_cast<size_t>(std::ceil(i*ratio)));
        smooth[i]=(prefix[hi+1]-prefix[lo])/static_cast<double>(hi-lo+1);
    }
    const size_t first=static_cast<size_t>(500.0*n/rate),last=static_cast<size_t>(2000.0*n/rate);
    double reference=0;
    for(size_t i=first;i<=last;++i)reference+=smooth[i];
    reference/=static_cast<double>(last-first+1);
    const double upper=std::min(16000.0,rate*0.4);
    for(size_t i=0;i<=n/2;++i) {
        const double hz=static_cast<double>(i)*rate/n;
        double weight=0;
        if(hz>20 && hz<upper*1.2) {
            weight=std::min({1.0,(hz-20)/20,(upper*1.2-hz)/(upper*0.2)});
            weight=0.5-0.5*std::cos(std::numbers::pi*weight);
        }
        const double gain=std::clamp(reference-smooth[i],-12.0,6.0)*weight;
        spectrum[i]=std::pow(10.0,gain/20);
        if(i && i<n/2)spectrum[n-i]=spectrum[i];
    }
    FFT(spectrum,true);
    // Symmetric 170 ms kernel, capped at 32769 taps (linear phase).
    const size_t half=std::min(size_t(16384),static_cast<size_t>(rate*0.085));
    std::vector<double> taps(2*half+1);
    for(size_t i=0;i<taps.size();++i) {
        const auto offset=static_cast<ptrdiff_t>(i)-static_cast<ptrdiff_t>(half);
        const size_t source=offset<0?n-static_cast<size_t>(-offset):static_cast<size_t>(offset);
        const double window=0.5+0.5*std::cos(std::numbers::pi*offset/half);
        taps[i]=spectrum[source].real()*window;
    }
    return taps;
}
}

std::shared_ptr<const Profile> LoadWav(const std::filesystem::path& path,Mode mode) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    if(!file)throw std::runtime_error("Cannot open FIR WAV.");
    const auto length=file.tellg();
    if(length<12 || length>16*1024*1024)throw std::runtime_error("WAV must be between 12 bytes and 16 MiB.");
    std::vector<unsigned char> bytes(static_cast<size_t>(length));
    file.seekg(0);file.read(reinterpret_cast<char*>(bytes.data()),length);
    if(!file || !Tag(bytes,0,"RIFF") || !Tag(bytes,8,"WAVE"))throw std::runtime_error("Expected a RIFF WAVE impulse file.");
    const size_t end=size_t(Read32(bytes,4))+8;
    if(end>bytes.size() || end<12)throw std::runtime_error("Truncated WAV.");
    size_t format=0,formatSize=0,data=0,dataSize=0;
    for(size_t p=12;p+8<=end;) {
        const size_t size=Read32(bytes,p+4),start=p+8;
        if(size>end-start)throw std::runtime_error("Invalid WAV chunk size.");
        if(Tag(bytes,p,"fmt ")){format=start;formatSize=size;}
        if(Tag(bytes,p,"data")){data=start;dataSize=size;}
        p=start+size+(size&1);
    }
    if(!format || formatSize<16 || !data || !dataSize)throw std::runtime_error("WAV is missing format or samples.");
    unsigned encoding=Read16(bytes,format),channels=Read16(bytes,format+2);
    const unsigned rate=Read32(bytes,format+4),align=Read16(bytes,format+12),bits=Read16(bytes,format+14);
    if(encoding==0xfffe) {
        const unsigned char tail[]={0,0,0x10,0,0x80,0,0,0xaa,0,0x38,0x9b,0x71};
        if(formatSize<40 || Read16(bytes,format+16)<22 || Read16(bytes,format+18)!=bits ||
           !std::equal(std::begin(tail),std::end(tail),bytes.begin()+format+28))
            throw std::runtime_error("Unsupported extensible WAV format.");
        encoding=Read32(bytes,format+24);
    }
    if((channels!=1 && channels!=2) || rate<8000 || rate>384000 ||
       !((encoding==1 && (bits==16 || bits==24 || bits==32)) || (encoding==3 && bits==32)) ||
       align!=channels*(bits/8) || dataSize%align)
        throw std::runtime_error("Use mono/stereo PCM 16/24/32-bit or Float32 WAV (8-384 kHz).");
    const size_t frames=dataSize/align;
    if(frames>MaxTaps)throw std::runtime_error("Impulse is too long: maximum 131072 samples. Export a shorter impulse.");
    auto profile=std::make_shared<Profile>();profile->rate=rate;profile->mode=mode;
    for(unsigned channel=0;channel<channels;++channel) {
        auto& taps=profile->taps[channel];taps.resize(frames);
        double energy=0;
        for(size_t i=0;i<frames;++i) {
            const size_t p=data+i*align+channel*(bits/8);
            double value;
            if(encoding==3)value=std::bit_cast<float>(Read32(bytes,p));
            else if(bits==16)value=std::bit_cast<int16_t>(static_cast<uint16_t>(Read16(bytes,p)))/32768.0;
            else if(bits==24) {
                int32_t v=int32_t(bytes[p])|(int32_t(bytes[p+1])<<8)|(int32_t(bytes[p+2])<<16);
                if(v&0x800000)v-=0x1000000;
                value=v/8388608.0;
            } else value=std::bit_cast<int32_t>(Read32(bytes,p))/2147483648.0;
            if(!std::isfinite(value) || std::abs(value)>64)throw std::runtime_error("Invalid or excessive WAV sample value.");
            taps[i]=value;energy+=value*value;
        }
        if(energy<1e-20)throw std::runtime_error("Impulse contains a silent channel.");
        if(mode==Mode::Measurement)taps=Correct(taps,rate);
    }
    if(channels==1)profile->taps[1]=profile->taps[0];
    for(size_t c=0;c<2;++c) {
        std::vector<Complex> spectrum(std::bit_ceil(std::max(size_t(32768),profile->taps[c].size()*2)));
        std::copy(profile->taps[c].begin(),profile->taps[c].end(),spectrum.begin());FFT(spectrum);
        auto& mag=profile->magnitude[c];mag.resize(spectrum.size()/2+1);
        for(size_t i=0;i<mag.size();++i)mag[i]=std::abs(spectrum[i]);
    }
    return profile;
}

double Profile::Magnitude(double hz) const {
    double power=0;
    for(const auto& mag:magnitude) {
        const double bin=std::clamp(hz*2*(mag.size()-1)/rate,0.0,static_cast<double>(mag.size()-1));
        const size_t lo=static_cast<size_t>(bin),hi=std::min(lo+1,mag.size()-1);
        const double v=mag[lo]+(mag[hi]-mag[lo])*(bin-lo);power+=v*v;
    }
    return std::sqrt(power/2); // Stereo power average for the single plot.
}

size_t Profile::ImpulseDelay(size_t channel) const {
    const auto& impulse=taps[channel];
    if(mode==Mode::Measurement)return (impulse.size()-1)/2;
    // Imported arbitrary-phase FIR has no single group delay. Align its main peak.
    return static_cast<size_t>(std::max_element(impulse.begin(),impulse.end(),
        [](double a,double b){return std::abs(a)<std::abs(b);})-impulse.begin());
}

Convolver::Convolver(std::shared_ptr<const Profile> profile,unsigned rate,bool enabled) {
    if(!profile)return;
    if(profile->rate!=rate)throw std::runtime_error("FIR WAV sample rate must match the DSP rate. Export WAV at the current device rate.");
    partitions_=(profile->taps[0].size()+Block-1)/Block;
    wet_=enabled?1:0;fadeStep_=1.0/(rate*0.03);
    for(size_t c=0;c<2;++c) {
        dryDelay_[c].resize(Block+profile->ImpulseDelay(c));
        auto& channel=channels_[c];channel.work.resize(2*Block);channel.sum.resize(2*Block);
        channel.filters.assign(partitions_,std::vector<Complex>(2*Block));
        channel.history=channel.filters;
        for(size_t p=0;p<partitions_;++p) {
            for(size_t i=0;i<Block && p*Block+i<profile->taps[c].size();++i)
                channel.filters[p][i]=profile->taps[c][p*Block+i];
            FFT(channel.filters[p]);
        }
    }
}
std::array<double,2> Convolver::Process(double left,double right,bool enabled) {
    if(!partitions_)return {left,right};
    std::array<double,2> output{};const double input[]={left,right};
    wet_=enabled?std::min(1.0,wet_+fadeStep_):std::max(0.0,wet_-fadeStep_);
    for(size_t c=0;c<2;++c) {
        auto& ch=channels_[c];
        const double dry=dryDelay_[c][dryPosition_[c]];
        dryDelay_[c][dryPosition_[c]]=input[c];
        dryPosition_[c]=(dryPosition_[c]+1)%dryDelay_[c].size();
        output[c]=dry*(1-wet_)+ch.output[position_]*wet_;
        ch.input[position_]=input[c];
    }
    if(++position_==Block) {
        position_=0;
        for(auto& ch:channels_) {
            std::fill(ch.work.begin(),ch.work.end(),Complex{});
            std::copy(ch.input.begin(),ch.input.end(),ch.work.begin());FFT(ch.work);
            std::copy(ch.work.begin(),ch.work.end(),ch.history[head_].begin());
            std::fill(ch.sum.begin(),ch.sum.end(),Complex{});
            for(size_t p=0;p<partitions_;++p) {
                const auto& history=ch.history[(head_+partitions_-p)%partitions_];
                for(size_t i=0;i<2*Block;++i)ch.sum[i]+=history[i]*ch.filters[p][i];
            }
            FFT(ch.sum,true);
            for(size_t i=0;i<Block;++i) {
                ch.output[i]=ch.sum[i].real()+ch.overlap[i];ch.overlap[i]=ch.sum[i+Block].real();
            }
        }
        head_=(head_+1)%partitions_;
    }
    return output;
}
}
