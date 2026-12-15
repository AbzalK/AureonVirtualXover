#pragma once
#include "CrossoverMode.h"

#include <atomic>
#include <string>
#include "ParametricEQ.h"
#include "Loudness.h"
#include "ProtectionDSP.h"
#include "SpectrumAnalyzer.h"
#include "FirConvolver.h"

static_assert(std::atomic<double>::is_always_lock_free);
static_assert(std::atomic<unsigned>::is_always_lock_free);
static_assert(std::atomic<int>::is_always_lock_free);
static_assert(std::atomic<bool>::is_always_lock_free);

struct DSPSettings
{
    EQSettings equalizer;
    LoudnessSettings loudness;
    ProtectionSettings protection;
    std::atomic<double> tiltDb{0.0};
    // GUI changes only while audio is stopped; latched by LiveDSP at startup.
    std::shared_ptr<const Fir::Profile> firProfile;
    std::atomic<bool> firEnabled{true};
    std::array<std::atomic<double>,3> delayMs{}; // LOW, MID, HIGH; stereo pairs
    std::atomic<int> crossoverSlope{24}; // HIGH crossover
    std::atomic<int> lowCrossoverSlope{24};
    SpectrumTransport spectrum;
    // Audio thread latches output overloads; UI consumes them between timer ticks.
    std::atomic<bool> outputClipped{false};
    // Set on GUI thread before starting audio; immutable while running.
    std::wstring captureDeviceId;
    std::wstring renderDeviceId;

    std::atomic<unsigned int> sampleRate{48000};
    std::atomic<unsigned int> actualSampleRate{0};
    std::atomic<bool> autoStart{true};

    std::atomic<bool> subMono{false}; // 3-band topology with mono LOW (2-way + Sub).
    std::atomic<int> bands{2}; // 0 (OFF), 2, 3, or TwoAndHalfWay; change only while stopped
    std::atomic<int> highRoute{1}; // 0 Front, 1 Rear, 2 Side, 3 Center/LFE
    std::atomic<int> midRoute{2};
    std::atomic<int> lowRoute{0};
    std::atomic<double> frequency{2500.0}; // 2-way crossover, or 3-way MID/HIGH
    std::atomic<double> lowFrequency{350.0}; // 3-way LOW/MID
    std::atomic<double> midGainDb{0.0};
    std::atomic<bool> midMute{false};
    std::atomic<double> lowGainDb{0.0};
    std::atomic<double> highGainDb{0.0};

    std::atomic<bool> lowMute{false};
    std::atomic<bool> highMute{false};

    std::atomic<unsigned> bufferedFrames{0};
    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
};
