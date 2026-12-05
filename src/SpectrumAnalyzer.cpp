#include "SpectrumAnalyzer.h"
#include <algorithm>
#include <cmath>
#include <numbers>

void SpectrumTransport::Push(float left,float right) noexcept {
    if(!enabled.load(std::memory_order_relaxed)) return;
    const unsigned write=write_.load(std::memory_order_relaxed);
    const unsigned next=(write+1)&(Capacity-1);
    if(next==read_.load(std::memory_order_acquire)) {
        overflow_.store(true,std::memory_order_relaxed);return;
    }
    samples_[write]={left,right,rate_,stream_};
    write_.store(next,std::memory_order_release);
}
bool SpectrumTransport::Pop(Sample& sample) noexcept {
    const unsigned read=read_.load(std::memory_order_relaxed);
    if(read==write_.load(std::memory_order_acquire)) return false;
    sample=samples_[read];
    read_.store((read+1)&(Capacity-1),std::memory_order_release);
    return true;
}
void SpectrumTransport::Discard() noexcept {
    read_.store(write_.load(std::memory_order_acquire),std::memory_order_release);
    overflow_.store(false,std::memory_order_relaxed);
}
void SpectrumAnalyzer::Clear() { position_=count_=0;ready_=false; }
void SpectrumAnalyzer::Configure(unsigned rate,std::uint32_t stream) {
    rate_=rate;stream_=stream;size_=8192;
    while(size_<MaxSize && static_cast<double>(size_)/rate<0.16) size_*=2;
    fftLeft_.resize(size_);fftRight_.resize(size_);window_.resize(size_);power_.resize(size_/2+1);
    windowSum_=0;
    for(size_t i=0;i<size_;++i) {
        window_[i]=0.5-0.5*std::cos(2*std::numbers::pi*i/size_);
        windowSum_+=window_[i];
    }
    Clear();
}
void SpectrumAnalyzer::FFT(std::vector<std::complex<double>>& data) {
    const size_t n=data.size();
    for(size_t i=1,j=0;i<n;++i) {
        size_t bit=n>>1;
        for(;j&bit;bit>>=1)j^=bit;
        j^=bit;if(i<j)std::swap(data[i],data[j]);
    }
    for(size_t length=2;length<=n;length<<=1) {
        const auto step=std::polar(1.0,-2*std::numbers::pi/length);
        for(size_t base=0;base<n;base+=length) {
            std::complex<double> phase{1,0};
            for(size_t j=0;j<length/2;++j) {
                const auto a=data[base+j],b=data[base+j+length/2]*phase;
                data[base+j]=a+b;data[base+j+length/2]=a-b;phase*=step;
            }
        }
    }
}
bool SpectrumAnalyzer::Update(SpectrumTransport& transport) {
    if(transport.TakeOverflow()) {transport.Discard();Clear();return false;}
    SpectrumTransport::Sample sample{};bool received=false;
    for(unsigned i=0;i<SpectrumTransport::Capacity && transport.Pop(sample);++i) {
        if(sample.rate<1000 || sample.rate>384000)continue;
        if(sample.rate!=rate_ || sample.stream!=stream_)Configure(sample.rate,sample.stream);
        left_[position_]=std::isfinite(sample.left)?sample.left:0;
        right_[position_]=std::isfinite(sample.right)?sample.right:0;
        position_=(position_+1)%size_;count_=std::min(count_+1,size_);received=true;
    }
    if(!received || count_<size_)return false;
    for(size_t i=0;i<size_;++i) {
        const size_t index=(position_+i)%size_;
        fftLeft_[i]=static_cast<double>(left_[index])*window_[i];
        fftRight_[i]=static_cast<double>(right_[index])*window_[i];
    }
    FFT(fftLeft_);FFT(fftRight_);
    for(size_t i=0;i<power_.size();++i) {
        const double scale=(i==0 || i==size_/2)?1/windowSum_:2/windowSum_;
        // Average powers, not samples: opposite-phase stereo must not cancel.
        power_[i]=0.5*(std::norm(fftLeft_[i])+std::norm(fftRight_[i]))*scale*scale;
    }
    ready_=true;return true;
}
double SpectrumAnalyzer::PowerAt(double frequency) const {
    if(!ready_ || frequency<0 || frequency>rate_/2.0)return 0;
    const double bin=frequency*size_/rate_;
    const auto lo=static_cast<size_t>(bin),hi=std::min(lo+1,power_.size()-1);
    return power_[lo]+(power_[hi]-power_[lo])*(bin-lo);
}
double SpectrumAnalyzer::PeakPower(double low,double high) const {
    if(!ready_)return 0;
    low=std::clamp(low,0.0,rate_/2.0);high=std::clamp(high,low,rate_/2.0);
    double peak=std::max(PowerAt(low),PowerAt(high));
    const auto first=static_cast<size_t>(std::ceil(low*size_/rate_));
    const auto last=static_cast<size_t>(std::floor(high*size_/rate_));
    for(size_t i=first;i<=last && i<power_.size();++i)peak=std::max(peak,power_[i]);
    return peak;
}
