#pragma once
#include "CrossoverMode.h"
#include "Biquad.h"
#include <array>

class DSPProcessor {
public:
    DSPProcessor();
    void Configure(double sampleRate, double lowFrequency, double highFrequency, int bands, int slope = 24, int lowSlope = 0);
    std::array<double,3> Magnitudes(double rate, double frequency) const;
    // LOW L/R, MID L/R, HIGH L/R
    std::array<float, 6> Process(float left, float right);
private:
    struct Chain {
        std::array<Biquad,4> filters;
        int count=2;
        void Configure(double rate,double cutoff,bool high,int slope);
        float Process(float x) { for(int i=0;i<count;++i)x=filters[i].Process(x);return x; }
        double Magnitude(double rate,double hz) const {
            double value=1;for(int i=0;i<count;++i)value*=filters[i].Magnitude(rate,hz);return value;
        }

    };
    std::array<Chain, 2> low_, midHighPass_, midLowPass_, high_;
    int bands_ = 2, slope_ = 24, lowSlope_ = 24;
};
