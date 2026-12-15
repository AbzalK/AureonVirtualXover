#include "ParametricEQ.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <iomanip>
#include <locale>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <utility>

EQConfig::EQConfig() {
    constexpr double frequencies[] = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    for (size_t i = 0; i < bands.size(); ++i) bands[i].frequency = frequencies[i];
}
bool ValidateEQ(const EQConfig& c, std::string& error) {
    error.clear();
    if (!std::isfinite(c.preampDb) || c.preampDb < -60 || c.preampDb > 24)
        error = "Preamp must be between -60 and +24 dB.";
    for (size_t i = 0; i < c.bands.size() && error.empty(); ++i) {
        const auto& b = c.bands[i];
        if (!std::isfinite(b.frequency) || b.frequency < 10 || b.frequency > 24000 ||
            !std::isfinite(b.gainDb) || b.gainDb < -18 || b.gainDb > 18 ||
            !std::isfinite(b.q) || b.q < 0.1 || b.q > 30 ||
            (b.type != EQType::Peak && b.type != EQType::LowShelf && b.type != EQType::HighShelf))
            error = "Band " + std::to_string(i + 1) + ": use 10..24000 Hz, -18..+18 dB and Q 0.1..30.";
    }
    return error.empty();
}
bool ParseAutoEQ(std::istream& input, EQConfig& result, std::string& error, bool migrateSavedSettings) {
    EQConfig parsed;
    parsed.enabled = true;
    for (auto& b : parsed.bands) b.enabled = false;
    const std::string n = R"(([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?))";
    const std::regex preamp("^Preamp\\s*:\\s*" + n + "\\s+dB\\s*$", std::regex::icase);
    const std::regex filter("^Filter\\s+(\\d+)\\s*:\\s*(ON|OFF)\\s+(PK|LSC|HSC)\\s+Fc\\s+" + n +
        "\\s+Hz\\s+Gain\\s+" + n + "\\s+dB\\s+Q\\s+" + n + "\\s*$", std::regex::icase);
    std::array<bool, 10> seen{};
    bool havePreamp = false, haveFilter = false;
    std::string line;
    int lineNumber = 0;
    error.clear();
    while (std::getline(input, line)) {
        ++lineNumber;
        if (lineNumber == 1 && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        if (auto comment = line.find('#'); comment != std::string::npos) line.erase(comment);
        const auto start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos) continue;
        line.erase(0, start);
        std::smatch m;
        try {
            // Parse numbers using the format's decimal point, independent of Windows locale.
            auto number = [](const std::ssub_match& match) {
                std::istringstream stream(match.str()); stream.imbue(std::locale::classic());
                double value; stream >> value;
                if (!stream || !std::isfinite(value)) throw std::invalid_argument("number");
                return value;
            };
            if (std::regex_match(line, m, preamp) && !havePreamp) {
                parsed.preampDb = number(m[1]); havePreamp = true;
            } else if (std::regex_match(line, m, filter)) {
                const int index = std::stoi(m[1].str()) - 1;
                if (index < 0 || index >= 10 || seen[index]) throw std::invalid_argument("index");
                seen[index] = true; haveFilter = true;
                auto& b = parsed.bands[index];
                b.enabled = std::toupper(static_cast<unsigned char>(m[2].str()[1])) == 'N';
                const char type = static_cast<char>(std::toupper(static_cast<unsigned char>(m[3].str()[0])));
                b.type = type == 'P' ? EQType::Peak : type == 'L' ? EQType::LowShelf : EQType::HighShelf;
                b.frequency = number(m[4]); b.gainDb = number(m[5]); b.q = number(m[6]);
            } else throw std::invalid_argument("syntax");
        } catch (const std::exception&) {
            error = "Invalid or unsupported AutoEQ line " + std::to_string(lineNumber) +
                ". Expected Preamp or Filter 1..10: ON/OFF PK/LSC/HSC Fc ... Hz Gain ... dB Q ...";
            return false;
        }
    }
    if (input.bad() || !haveFilter) { error = "Cannot read a parametric preset (no filters). Use AutoEQ ParametricEQ.txt, not GraphicEQ or CSV."; return false; }
    if(migrateSavedSettings)for(auto& band:parsed.bands)
        if(std::abs(band.gainDb)<=30)band.gainDb=std::clamp(band.gainDb,-18.0,18.0);
    if (!ValidateEQ(parsed, error)) return false;
    result = parsed;
    return true;
}
std::string SerializeAutoEQ(const EQConfig& c) {
    std::ostringstream out; out.imbue(std::locale::classic()); out << std::setprecision(17);
    out << "Preamp: " << c.preampDb << " dB\n";
    const char* types[] = {"PK", "LSC", "HSC"};
    for (size_t i = 0; i < c.bands.size(); ++i) {
        const auto& b = c.bands[i];
        out << "Filter " << i + 1 << ": " << (b.enabled ? "ON " : "OFF ") << types[static_cast<int>(b.type)]
            << " Fc " << b.frequency << " Hz Gain " << b.gainDb << " dB Q " << b.q << '\n';
    }
    return out.str();
}
EQConfig EQSettings::Get() const { std::lock_guard lock(mutex_); return config_; }
void EQSettings::Set(const EQConfig& c) {
    std::string error;
    if (!ValidateEQ(c, error)) throw std::invalid_argument(error);
    std::lock_guard lock(mutex_); // Control threads only.
    config_ = c;
    slots_[writer_] = c;
    writer_ = middle_.exchange(writer_ | Updated, std::memory_order_acq_rel) & ~Updated;
}
EQConfig EQSettings::AudioSnapshot() noexcept {
    if (middle_.load(std::memory_order_relaxed) & Updated)
        reader_ = middle_.exchange(reader_, std::memory_order_acq_rel) & ~Updated;
    return slots_[reader_];
}
void ParametricEQ::Configure(double rate, const EQConfig& c) {
    std::string error;
    if (!std::isfinite(rate) || rate < 1000 || !ValidateEQ(c, error))
        throw std::invalid_argument("Invalid EQ configuration: " + error);
    config_ = c;
    preamp_ = std::pow(10.0, c.preampDb / 20.0);
    for (auto& channel : filters_)
        for (size_t i = 0; i < channel.size(); ++i) {
            const auto& b = c.bands[i];
            channel[i].SetEqualizer(rate, b.frequency, b.gainDb, b.q, static_cast<int>(b.type));
        }
}
std::array<double, 2> ParametricEQ::Process(double l, double r) {
    std::array<double, 2> out{l, r};
    if (!config_.enabled) return out;
    for (size_t c = 0; c < 2; ++c) {
        out[c] *= preamp_;
        for (size_t i = 0; i < 10; ++i)
            if (config_.bands[i].enabled) out[c] = filters_[c][i].Process(out[c]);
    }
    return out;
}
LiveEQ::LiveEQ(EQSettings& settings, double rate) : settings_(settings), rate_(rate), target_(settings.AudioSnapshot()),
    fadeLength_(std::max(1, static_cast<int>(rate * 0.02))), fadePosition_(fadeLength_) {
    active_.Configure(rate, target_);
}
std::array<double, 2> LiveEQ::Process(double l, double r) {
    if (++poll_ >= 128) {
        poll_ = 0;
        if (const auto next = settings_.AudioSnapshot(); fadePosition_ >= fadeLength_ && next != target_) {
            target_ = next; pending_.Configure(rate_, next); fadePosition_ = 0;
        }
    }
    auto out = active_.Process(l, r);
    if (fadePosition_ < fadeLength_) {
        const auto next = pending_.Process(l, r);
        const double t = static_cast<double>(++fadePosition_) / fadeLength_;
        for (size_t c = 0; c < 2; ++c) out[c] = out[c] * (1 - t) + next[c] * t;
        if (fadePosition_ == fadeLength_) std::swap(active_, pending_);
    }
    return out;
}
