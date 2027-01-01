#pragma once
#include <array>
#if defined(_M_X64) || defined(__SSE2__)
#include <emmintrin.h>
#endif

class Biquad
{
public:
    void SetLowPass(double sampleRate, double frequency, double q = 0.7071067811865476);
    void SetHighPass(double sampleRate, double frequency, double q = 0.7071067811865476, bool preserveState = false);
    // type: 0 peaking, 1 low shelf, 2 high shelf; shelf Q follows AutoEQ.
    void SetEqualizer(double sampleRate, double frequency, double gainDb, double q, int type);

    double Process(double input);
    std::array<double, 2> ProcessStereo(std::array<double, 2> input);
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

    double ProcessChannel(double input, double& z1, double& z2) const;
    std::array<double, 2> z1_{};
    std::array<double, 2> z2_{};
};

inline std::array<double, 2> Biquad::ProcessStereo(std::array<double, 2> input)
{
#if defined(_M_X64) || defined(__SSE2__)
    // Transposed Direct Form II, one independent channel per SSE2 lane.
    const auto x = _mm_loadu_pd(input.data());
    const auto y = _mm_add_pd(_mm_mul_pd(_mm_set1_pd(b0_), x), _mm_loadu_pd(z1_.data()));
    const auto first = _mm_sub_pd(_mm_mul_pd(_mm_set1_pd(b1_), x), _mm_mul_pd(_mm_set1_pd(a1_), y));
    const auto second = _mm_sub_pd(_mm_mul_pd(_mm_set1_pd(b2_), x), _mm_mul_pd(_mm_set1_pd(a2_), y));
    const auto sign = _mm_set1_pd(-0.0);
    const auto threshold = _mm_set1_pd(1e-30);
    const auto nextZ1 = _mm_add_pd(first, _mm_loadu_pd(z2_.data()));
    const auto tinyZ1 = _mm_cmplt_pd(_mm_andnot_pd(sign, nextZ1), threshold);
    const auto tinyZ2 = _mm_cmplt_pd(_mm_andnot_pd(sign, second), threshold);
    _mm_storeu_pd(z1_.data(), _mm_andnot_pd(tinyZ1, nextZ1));
    _mm_storeu_pd(z2_.data(), _mm_andnot_pd(tinyZ2, second));
    _mm_storeu_pd(input.data(), y);
    return input;
#else
    return {ProcessChannel(input[0], z1_[0], z2_[0]), ProcessChannel(input[1], z1_[1], z2_[1])};
#endif
}
