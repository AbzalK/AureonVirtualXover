#pragma once

// Persisted mode IDs; 25 is a 2.5-way crossover with three stereo outputs.
inline constexpr int TwoAndHalfWay = 25;
inline constexpr bool HasMidOutput(int mode) { return mode == 3 || mode == TwoAndHalfWay; }
