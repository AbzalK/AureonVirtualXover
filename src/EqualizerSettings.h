#pragma once
#include "ParametricEQ.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string>

void LoadEqualizerSettings(EQSettings& settings, const std::wstring& path);
bool SaveEqualizerSettings(const EQSettings& settings, const std::wstring& path);
