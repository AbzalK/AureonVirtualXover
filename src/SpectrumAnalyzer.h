#pragma once
#include <array>
#include <atomic>
#include <complex>
#include <cstdint>
#include <memory>
#include <vector>

// Single audio producer / single UI consumer. Never blocks the audio thread.
class SpectrumTransport {
public:
    struct Sample { float left, right; unsigned rate; std::uint32_t stream; };
    static constexpr unsigned Capacity = 65536;
    SpectrumTransport() : samples_(std::make_unique<Sample[]>(Capacity)) {}
    void BeginStream(unsigned rate) { rate_ = rate; ++stream_; }
    void Push(float left, float right) noexcept;
    bool Pop(Sample& sample) noexcept;
    void Discard() noexcept;
    bool TakeOverflow() { return overflow_.exchange(false, std::memory_order_relaxed); }
    std::atomic<bool> enabled{false};
private:
    std::unique_ptr<Sample[]> samples_;
    alignas(64) std::atomic<unsigned> write_{0};
    alignas(64) std::atomic<unsigned> read_{0};
    std::atomic<bool> overflow_{false};
    unsigned rate_ = 48000;
    std::uint32_t stream_ = 0;
};

class SpectrumAnalyzer {
public:
    static constexpr size_t MaxSize = 32768;
    // Called only on the UI thread. Retains overlapping history between frames.
    bool Update(SpectrumTransport& transport);
    void Clear();
    double PowerAt(double frequency) const;
    double PeakPower(double lowHz, double highHz) const;
    bool Ready() const { return ready_; }
    unsigned SampleRate() const { return rate_; }
    size_t Size() const { return size_; }
private:
    static void FFT(std::vector<std::complex<double>>& data);
    void Configure(unsigned rate, std::uint32_t stream);
    std::array<float, MaxSize> left_{}, right_{};
    std::vector<std::complex<double>> fftLeft_, fftRight_;
    std::vector<double> window_, power_;
    size_t size_=0, position_=0, count_=0;
    unsigned rate_=0;
    std::uint32_t stream_=0;
    double windowSum_=1;
    bool ready_=false;
};
