#pragma once
#include "CrossoverMode.h"
#include <array>

struct OutputRouting {
    int bands = 2;
    // HIGH, MID, LOW; routes: Front, Rear, Side, Center/LFE.
    std::array<int, 3> routes{1, 2, 0};
    bool operator==(const OutputRouting&) const = default;
};

inline OutputRouting AdaptOutputRouting(OutputRouting config, unsigned channels) {
    if (config.bands==0 || (channels != 4 && channels != 8)) return config;
    if (channels == 4) config.bands = 2;
    const int count = channels == 4 ? 2 : 4;
    std::array<bool, 4> used{};
    // Preserve valid assignments first, so repairing one band never steals
    // another band's existing physical output.
    for (int band : {0, 2, 1}) {
        if (band == 1 && !HasMidOutput(config.bands)) continue;
        int& route = config.routes[band];
        if(route==-1)continue; // Explicitly disconnected.
        if (route >= 0 && route < count && !used[route]) used[route] = true;
        else route = -2;
    }
    for (int band : {0, 2, 1}) {
        if (band == 1 && !HasMidOutput(config.bands)) continue;
        int& route = config.routes[band];
        if (route >= -1) continue;
        for (int candidate = 0; candidate < count; ++candidate) {
            if (!used[candidate]) { route = candidate; used[candidate] = true; break; }
        }
    }
    return config;
}
