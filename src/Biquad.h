#pragma once

class Biquad
{
public:
    void SetLowPass(double sampleRate, double frequency, double q = 0.7071067811865476);
    void SetHighPass(double sampleRate, double frequency, double q = 0.7071067811865476, bool preserveState = false);
    // type: 0 peaking, 1 low shelf, 2 high shelf; shelf Q follows AutoEQ.
    void SetEqualizer(double sampleRate, double frequency, double gainDb, double q, int type);

    double Process(double input);
    void Reset();
    double Magnitude(double sampleRate, double frequency) const;

private:
    void Configure(
        double b0, double b1, double b2,
        double a0, double a1, double a2
    );

    double b0_ = 1.0;
    double b1_ = 0.0;
    double b2_ = 0.0;
    double a1_ = 0.0;
    double a2_ = 0.0;

    double z1_ = 0.0;
    double z2_ = 0.0;
};
