#pragma once
#include "CrossoverMode.h"

#include <atomic>
#include <string>
#include "ParametricEQ.h"
#include "Loudness.h"
#include "ProtectionDSP.h"
#include "SpectrumAnalyzer.h"
#include "FirConvolver.h"

struct DSPSettings
{
    EQSettings equalizer;
    LoudnessSettings loudness;
    ProtectionSettings protection;
    std::atomic<float> tiltDb{0.f};
    // GUI changes only while audio is stopped; latched by LiveDSP at startup.
    std::shared_ptr<const Fir::Profile> firProfile;
    std::atomic<bool> firEnabled{true};
    std::array<std::atomic<float>,3> delayMs{}; // LOW, MID, HIGH; stereo pairs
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
    std::atomic<float> frequency{2500.0f}; // 2-way crossover, or 3-way MID/HIGH
    std::atomic<float> lowFrequency{350.0f}; // 3-way LOW/MID
    std::atomic<float> midGainDb{0.0f};
    std::atomic<bool> midMute{false};
    std::atomic<float> lowGainDb{0.0f};
    std::atomic<float> highGainDb{0.0f};

    std::atomic<bool> lowMute{false};
    std::atomic<bool> highMute{false};

    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
};
