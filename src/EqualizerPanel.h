#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

struct DSPSettings;
HWND CreateEqualizerPanel(HWND owner, DSPSettings& settings, const std::wstring& configPath);
void SetEqualizerSampleRate(HWND panel, double rate);
void SetEqualizerMoveSize(HWND panel, bool moving);
