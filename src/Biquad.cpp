
#include "Biquad.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace
{


    double ClampFrequency(double sampleRate, double frequency)
    {
        return std::clamp(
            frequency,
            1.0,
            sampleRate * 0.49
        );
    }
}

void Biquad::Configure(
    double b0, double b1, double b2,
    double a0, double a1, double a2
)
{
    b0_ = b0 / a0;
    b1_ = b1 / a0;
    b2_ = b2 / a0;
    a1_ = a1 / a0;
    a2_ = a2 / a0;

    Reset();
}

void Biquad::SetLowPass(
    double sampleRate,
    double frequency, double q
)
{
    frequency = ClampFrequency(sampleRate, frequency);

    const double omega =
        2.0 * std::numbers::pi * frequency / sampleRate;

    const double cosine = std::cos(omega);
    const double alpha =
        std::sin(omega) / (2.0 * q);

    const double b0 = (1.0 - cosine) / 2.0;
    const double b1 = 1.0 - cosine;
    const double b2 = (1.0 - cosine) / 2.0;

    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosine;
    const double a2 = 1.0 - alpha;

    Configure(b0, b1, b2, a0, a1, a2);
}

void Biquad::SetHighPass(
    double sampleRate,
    double frequency, double q, bool preserveState
)
{
    frequency = ClampFrequency(sampleRate, frequency);

    const double omega =
        2.0 * std::numbers::pi * frequency / sampleRate;

    const double cosine = std::cos(omega);
    const double alpha =
        std::sin(omega) / (2.0 * q);

    const double b0 = (1.0 + cosine) / 2.0;
    const double b1 = -(1.0 + cosine);
    const double b2 = (1.0 + cosine) / 2.0;

    const double a0 = 1.0 + alpha;
    const double a1 = -2.0 * cosine;
    const double a2 = 1.0 - alpha;

    const auto oldZ1=z1_,oldZ2=z2_;
    Configure(b0, b1, b2, a0, a1, a2);
    if(preserveState){z1_=oldZ1;z2_=oldZ2;}
}

void Biquad::SetEqualizer(double rate, double frequency, double gainDb, double q, int type)
{
    const double w = 2.0 * std::numbers::pi * ClampFrequency(rate, frequency) / rate;
    const double c = std::cos(w), a = std::pow(10.0, gainDb / 40.0);
    const double alpha = std::sin(w) / (2.0 * q);
    const double beta = 2.0 * std::sqrt(a) * alpha;
    if (type == 1) {
        Configure(a*((a+1)-(a-1)*c+beta), 2*a*((a-1)-(a+1)*c), a*((a+1)-(a-1)*c-beta),
                  (a+1)+(a-1)*c+beta, -2*((a-1)+(a+1)*c), (a+1)+(a-1)*c-beta);
    } else if (type == 2) {
        Configure(a*((a+1)+(a-1)*c+beta), -2*a*((a-1)+(a+1)*c), a*((a+1)+(a-1)*c-beta),
                  (a+1)-(a-1)*c+beta, 2*((a-1)-(a+1)*c), (a+1)-(a-1)*c-beta);
    } else {
        Configure(1+alpha*a, -2*c, 1-alpha*a, 1+alpha/a, -2*c, 1-alpha/a);
    }
}

double Biquad::Process(double input)
{
    return ProcessChannel(input, z1_[0], z2_[0]);
}

double Biquad::ProcessChannel(double input, double& z1, double& z2) const
{
    const double output = b0_ * input + z1;
    z1 = b1_ * input - a1_ * output + z2;
    z2 = b2_ * input - a2_ * output;
    if (std::abs(z1) < 1e-30) z1 = 0.0;
    if (std::abs(z2) < 1e-30) z2 = 0.0;
    return output;
}

void Biquad::Reset()
{
    z1_ = {};
    z2_ = {};
}

double Biquad::Magnitude(double rate, double frequency) const {
    const auto z = std::polar(1.0, -2.0 * std::numbers::pi * frequency / rate);
    return std::abs((b0_ + b1_ * z + b2_ * z * z) / (1.0 + a1_ * z + a2_ * z * z));
}
