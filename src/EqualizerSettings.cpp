// Settings persistence shared by the embedded PEQ panel and the main window.
#include "EqualizerSettings.h"
#include <sstream>

namespace {
std::wstring Wide(const std::string& s) { return {s.begin(), s.end()}; }
}
bool SaveEqualizerSettings(const EQSettings& settings, const std::wstring& path) {
    const auto config = settings.Get();
    std::istringstream preset(SerializeAutoEQ(config));
    std::string line;
    for (int i = 0; std::getline(preset, line); ++i) {
        const auto key = L"Line" + std::to_wstring(i);
        if (!WritePrivateProfileStringW(L"ParametricEQ", key.c_str(), Wide(line).c_str(), path.c_str())) return false;
    }
    return WritePrivateProfileStringW(L"ParametricEQ", L"Enabled", config.enabled ? L"1" : L"0", path.c_str()) != FALSE;
}
void LoadEqualizerSettings(EQSettings& settings, const std::wstring& path) {
    std::ostringstream text;
    for (int i = 0; i <= 10; ++i) {
        wchar_t line[512]{};
        const auto key = L"Line" + std::to_wstring(i);
        GetPrivateProfileStringW(L"ParametricEQ", key.c_str(), L"", line, 512, path.c_str());
        const std::wstring wide(line);
        for (wchar_t ch : wide) text << (ch <= 127 ? static_cast<char>(ch) : '?');
        text << '\n';
    }
    EQConfig config; std::string error; std::istringstream input(text.str());
    if (ParseAutoEQ(input, config, error, true)) {
        config.enabled = GetPrivateProfileIntW(L"ParametricEQ", L"Enabled", 0, path.c_str()) != 0;
        settings.Set(config);
    }
}
