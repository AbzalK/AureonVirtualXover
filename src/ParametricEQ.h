#pragma once
#include "Biquad.h"
#include <array>
#include <istream>
#include <mutex>
#include <string>

enum class EQType { Peak, LowShelf, HighShelf };
struct EQBand {
    bool enabled = true;
    EQType type = EQType::Peak;
    double frequency = 1000.0, gainDb = 0.0, q = 1.0;
    bool operator==(const EQBand&) const = default;
};
struct EQConfig {
    bool enabled = false;
    double preampDb = 0.0;
    std::array<EQBand, 10> bands{};
    EQConfig();
    bool operator==(const EQConfig&) const = default;
};
bool ValidateEQ(const EQConfig& config, std::string& error);
// Transactional: leaves result unchanged on any error. AutoEQ / Equalizer APO PEQ text.
bool ParseAutoEQ(std::istream& input, EQConfig& result, std::string& error, bool migrateSavedSettings = false);
std::string SerializeAutoEQ(const EQConfig& config);

class EQSettings {
public:
    EQConfig Get() const;
    void Set(const EQConfig& config);
    bool TryGet(EQConfig& config) const;
private:
    mutable std::mutex mutex_;
    EQConfig config_;
};

class ParametricEQ {
public:
    void Configure(double sampleRate, const EQConfig& config);
    std::array<float, 2> Process(float left, float right);
private:
    EQConfig config_;
    float preamp_ = 1.0f;
    std::array<std::array<Biquad, 10>, 2> filters_;
};

class LiveEQ {
public:
    LiveEQ(EQSettings& settings, double sampleRate);
    std::array<float, 2> Process(float left, float right);
private:
    EQSettings& settings_;
    double rate_;
    EQConfig target_;
    ParametricEQ active_, pending_;
    int fadeLength_, fadePosition_, poll_ = 0;
};
