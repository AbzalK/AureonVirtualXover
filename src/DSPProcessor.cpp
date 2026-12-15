#include "DSPProcessor.h"
#include <cmath>
#include <numbers>
#include <stdexcept>

DSPProcessor::DSPProcessor() { Configure(48000.0, 350.0, 2500.0, 2); }
void DSPProcessor::Configure(double rate, double low, double high, int bands,int slope,int lowSlope) {
    if(lowSlope==0)lowSlope=slope;
    if (!std::isfinite(rate) || !std::isfinite(low) || !std::isfinite(high) ||
        rate <= 0 || low <= 0 || high <= 0 || high >= rate / 2 ||
        (lowSlope<12 || lowSlope>48 || lowSlope%12!=0) || (slope<12 || slope>48 || slope%12!=0) || (bands != 2 && !HasMidOutput(bands)) || (HasMidOutput(bands) && low >= high))
        throw std::invalid_argument("Invalid crossover configuration");
    bands_ = bands;slope_=slope;lowSlope_=lowSlope;
    for (int c=0; c<2; ++c) {
        const double lowCut = HasMidOutput(bands) ? low : high;
        low_[c].Configure(rate,lowCut,false,HasMidOutput(bands)?lowSlope:slope);
        midHighPass_[c].Configure(rate,low,true,lowSlope);
        midLowPass_[c].Configure(rate,high,false,slope);
        high_[c].Configure(rate,high,true,slope);
    }
}
std::array<double, 6> DSPProcessor::Process(double l, double r) {
    const double in[2] = {l,r};
    std::array<double,6> out{};
    for (int c=0;c<2;++c) {
        out[c] = low_[c].Process(in[c]);
        if (HasMidOutput(bands_)) out[2+c] = midLowPass_[c].Process(
            bands_==TwoAndHalfWay ? in[c] : midHighPass_[c].Process(in[c]));
        out[4+c] = high_[c].Process(in[c]);
    }
    // Propagate each LR junction's polarity correction through the upper branches.
    const bool invertMid=bands_==3 && lowSlope_%24==12;
    const bool invertHigh=invertMid != (slope_%24==12);
    if(invertMid) {out[2]=-out[2];out[3]=-out[3];}
    if(invertHigh) {out[4]=-out[4];out[5]=-out[5];}
    return out;
}

void DSPProcessor::Chain::Configure(double rate,double cutoff,bool high,int slope) {
    count=0;
    const auto second=[&](double q) {
        if(high)filters[count].SetHighPass(rate,cutoff,q);else filters[count].SetLowPass(rate,cutoff,q);
        ++count;
    };
    // Linkwitz-Riley: two identical Butterworth filters of half the order.
    const int half=slope/12;
    if(half%2)second(0.5); // two first-order sections combined
    for(int repeat=0;repeat<2;++repeat)
        for(int k=0;k<half/2;++k)
            second(1/(2*std::sin((2*k+1)*std::numbers::pi/(2*half))));

}
std::array<double,3> DSPProcessor::Magnitudes(double rate,double hz) const {
    return {low_[0].Magnitude(rate,hz),HasMidOutput(bands_)?(bands_==TwoAndHalfWay?1:midHighPass_[0].Magnitude(rate,hz))*midLowPass_[0].Magnitude(rate,hz):0,
        high_[0].Magnitude(rate,hz)};
}
