#pragma once
#include <array>
#include <complex>
#include <filesystem>
#include <memory>
#include <vector>

namespace Fir {
enum class Mode { Correction, Measurement };
struct Profile {
    unsigned rate = 0;
    Mode mode = Mode::Correction;
    std::array<std::vector<double>,2> taps;
    std::array<std::vector<double>,2> magnitude;
    double Magnitude(double hz) const;
    size_t ImpulseDelay(size_t channel) const;
};
// Offline only. Throws on unsupported, corrupt or silent files.
std::shared_ptr<const Profile> LoadWav(const std::filesystem::path& path, Mode mode);

class Convolver {
public:
    static constexpr size_t Block = 512;
    explicit Convolver(std::shared_ptr<const Profile> profile, unsigned rate, bool enabled=true);
    std::array<double,2> Process(double left, double right, bool enabled=true);
private:
    using Complex = std::complex<double>;
    struct Channel {
        std::vector<std::vector<Complex>> filters, history;
        std::vector<Complex> work, sum;
        std::array<double,Block> input{}, output{}, overlap{};
    };
    std::array<Channel,2> channels_;
    size_t position_=0, head_=0, partitions_=0;
    std::array<std::vector<double>,2> dryDelay_;
    std::array<size_t,2> dryPosition_{};
    double wet_=1, fadeStep_=1;
};
}
