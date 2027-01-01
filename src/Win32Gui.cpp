
#include "Win32Gui.h"
#include "AudioBridge.h"
#include "DSPSettings.h"
#include "EqualizerPanel.h"
#include "EqualizerSettings.h"
#include "OutputRouting.h"
#include "StudioTheme.h"
#include "StudioBrand.h"
#include "HoldExitButton.h"
#include "ControlHints.h"
#include "WindowsStartup.h"
#include <shellapi.h>
#include <endpointvolume.h>
#include <cmath>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <combaseapi.h>
#include <commctrl.h>
#include <commdlg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <initguid.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propkey.h>
#pragma comment(lib, "uuid.lib")
#include <wrl/client.h>
#include <vector>
#include <filesystem>
#include <cstdlib>
#include <algorithm>
#include <utility>

#include <atomic>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <cstdint>
#include <cstring>

static const PROPERTYKEY kAudioEngineDeviceFormat = {
    { 0xF19F064D, 0x082C, 0x4E27,
      { 0xBC, 0x73, 0x68, 0x82, 0xA1, 0xBB, 0x8E, 0x4C } },
    0
};

namespace
{
    constexpr int ID_SUBSONIC=330, ID_SUB_FREQ=331, ID_LIMITER=332, ID_LIMIT_LEVEL=333;
    constexpr int ID_TILT=335;
    constexpr int ID_FIR_LOAD=336, ID_FIR_MEASURE=337, ID_FIR_CLEAR=338, ID_FIR_TOGGLE=339;
    constexpr int ID_WINDOWS_STARTUP=334;
    constexpr int ID_DELAY_BASE=320;
    constexpr int ID_LOUDNESS=310, ID_LOUDNESS_STRENGTH=311, ID_LOUDNESS_REFERENCE=312;
    constexpr int ID_HOLD_EXIT = 309;
    constexpr int ID_LANGUAGE = 308;
    constexpr int ID_THEME = 340;
    constexpr int ID_RATE = 306;
    constexpr int ID_FORMAT_REFRESH = 307;
    constexpr int ID_INPUT = 301;
    constexpr int ID_OUTPUT = 302;
    constexpr int ID_REFRESH = 303;
    constexpr int ID_START_BUTTON = 304;
    constexpr int ID_STOP_BUTTON = 305;
    constexpr int ID_FREQ = 101;
    constexpr int ID_LOW = 102;
    constexpr int ID_HIGH = 103;
    constexpr int ID_LOW_MUTE = 104;
    constexpr int ID_HIGH_MUTE = 105;
    constexpr int ID_BANDS = 106;
    constexpr int ID_SLOPE = 113;
    constexpr int ID_LOW_SLOPE = 114;
    constexpr int ID_LOW_FREQ = 107;
    constexpr int ID_MID = 108;
    constexpr int ID_MID_MUTE = 109;
    constexpr int ID_HIGH_ROUTE = 110;
    constexpr int ID_MID_ROUTE = 111;
    constexpr int ID_LOW_ROUTE = 112;



    constexpr int ID_EXIT        = 2050;
    constexpr int ID_TRAY_OPEN = 2051;
    constexpr UINT WM_TRAY = WM_APP + 20;
    constexpr UINT TrayIconId = 1;

    struct DeviceEntry { std::wstring id, name; };

    enum class EngineStatus { Stopped, Starting, Running, Error };

    struct GuiState
    {
        DSPSettings settings;
        std::thread audioThread;
        std::mutex errorMutex;
        std::string error;
        std::atomic<bool> failed{false};

        std::vector<DeviceEntry> inputs, outputs;
        HWND inputCombo = nullptr, outputCombo = nullptr;
        HWND startupButton=nullptr,tiltSlider=nullptr,tiltLabel=nullptr;
        HWND firStatus=nullptr;
        HWND firToggle=nullptr,signalFlow=nullptr;
        std::wstring firPath,firLoadError;
        Fir::Mode firMode=Fir::Mode::Correction;
        HWND subButton=nullptr,subSlider=nullptr,subLabel=nullptr,limitButton=nullptr,limitSlider=nullptr,limitLabel=nullptr;
        HWND loudnessButton=nullptr,loudnessStrength=nullptr,loudnessReference=nullptr,loudnessStatus=nullptr;
        Microsoft::WRL::ComPtr<IAudioEndpointVolume> endpointVolume;
        std::wstring volumeDeviceId;
        std::array<HWND,3> delaySliders{},delayValues{};
        HWND delayUnits=nullptr;
        HWND languageCombo = nullptr;
        HWND rateCombo = nullptr;
        HWND inputFormat = nullptr, outputFormat = nullptr, formatStatus = nullptr;
        std::wstring configPath, savedInputId, savedOutputId;
        bool configLoaded = false;
        bool initializing = true;
        bool allowAutoStart = true;
        HWND startButton = nullptr, stopButton = nullptr;
        bool starting = false;
        bool errorShown = false;
        bool wantRunning = false;
        bool formatSnapshotValid = false;
        unsigned lastInputRate = 0, lastOutputRate = 0;
        unsigned lastInputMixRate = 0, lastOutputMixRate = 0;
        unsigned lastOutputChannels = 0;
        std::wstring routingNotice;
        std::atomic<unsigned> endpointEvents{0};
        unsigned processedEndpointEvents = 0;
        unsigned timerTicks = 0;
        HWND slopeSlider = nullptr, slopeValue = nullptr;
        HWND lowSlopeSlider = nullptr, lowSlopeValue = nullptr;
        HWND freqSlider = nullptr;
        HWND lowSlider = nullptr;
        HWND highSlider = nullptr;
        HWND midSlider = nullptr, midValue = nullptr, midMute = nullptr;
        HWND lowFreqSlider = nullptr, lowFreqValue = nullptr, lowFreqLabel = nullptr;
        HWND bandCombo = nullptr, lowGroup = nullptr;
        HWND routeCombo[3]{};
        HWND midGroup = nullptr;
        bool updatingRoutes = false;

        HWND freqValue = nullptr;
        HWND lowValue = nullptr;
        HWND highValue = nullptr;
        HWND status = nullptr;
        HWND versionLabel = nullptr;
        HWND equalizerPanel = nullptr;
        struct Placement { HWND control; int x, y, width, height; };
        std::vector<Placement> placements;
        EngineStatus engineStatus = EngineStatus::Stopped;
        std::wstring statusText;
        HWND trayWindow = nullptr;
        bool trayAdded = false;
    };

    void UpdateFirUi(GuiState& s) {
        const bool loaded=bool(s.settings.firProfile),enabled=loaded && s.settings.firEnabled.load();
        if(loaded) {
            const auto& fir=*s.settings.firProfile;
            const double delay=1000.0*(Fir::Convolver::Block+(fir.mode==Fir::Mode::Measurement?(fir.taps[0].size()-1)/2:0))/fir.rate;
            wchar_t details[160]{};
            swprintf_s(details,L"%s | %u Hz | %zu taps | %.1f ms + WAV delay | ",fir.mode==Fir::Mode::Measurement?L"Flat FIR":L"FIR",fir.rate,fir.taps[0].size(),delay);
            const std::wstring label=details+std::filesystem::path(s.firPath).filename().wstring();
            SetWindowTextW(s.firStatus,label.c_str());
        } else SetWindowTextW(s.firStatus,s.firLoadError.empty()?L"No FIR loaded":s.firLoadError.c_str());
        EnableWindow(s.firToggle,loaded);
        SetWindowTextW(s.firToggle,enabled?L"FIR ON":L"FIR OFF");
        SetWindowTextW(s.signalFlow,enabled?
            L"SIGNAL FLOW   Input > EQ > FIR > Crossover > Output":loaded?
            L"SIGNAL FLOW   Input > EQ > FIR bypass > Crossover > Output":
            L"SIGNAL FLOW   Stereo input  >  Parametric EQ  >  Crossover  >  Output");
        if(s.equalizerPanel)InvalidateRect(s.equalizerPanel,nullptr,FALSE);
    }

    void UpdateProtectionUi(GuiState& s) {
        SetWindowTextW(s.subButton,s.settings.protection.subsonic?L"Subsonic ON":L"Subsonic OFF");
        SetWindowTextW(s.limitButton,s.settings.protection.limiter?L"Limiter ON":L"Limiter OFF");
        wchar_t text[64]{};
        swprintf_s(text,L"%.0f Hz",s.settings.protection.cutoff.load());SetWindowTextW(s.subLabel,text);
        swprintf_s(text,L"%.1f dBFS",s.settings.protection.ceilingDb.load());SetWindowTextW(s.limitLabel,text);
    }

    void UpdateLoudnessVolume(GuiState& s) {
        const int selected=static_cast<int>(SendMessageW(s.outputCombo,CB_GETCURSEL,0,0));
        const std::wstring id=selected>=0 && static_cast<size_t>(selected)<s.outputs.size()?s.outputs[selected].id:L"";
        if(id!=s.volumeDeviceId){s.endpointVolume.Reset();s.volumeDeviceId=id;s.settings.loudness.available=false;}
        if(!s.endpointVolume && !id.empty()) {
            Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
            Microsoft::WRL::ComPtr<IMMDevice> device;
            if(SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&enumerator))) &&
                SUCCEEDED(enumerator->GetDevice(id.c_str(),&device)))
                device->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,reinterpret_cast<void**>(s.endpointVolume.GetAddressOf()));
        }
        float db=0,scalar=0;
        const bool available=s.endpointVolume && SUCCEEDED(s.endpointVolume->GetMasterVolumeLevel(&db)) &&
            SUCCEEDED(s.endpointVolume->GetMasterVolumeLevelScalar(&scalar)) && std::isfinite(db);
        s.settings.loudness.volumeDb.store(db);s.settings.loudness.available.store(available);
        if(!available)s.endpointVolume.Reset();
        EnableWindow(s.loudnessReference,available);
        const auto caption=s.settings.loudness.enabled.load()?L"Loudness ON":L"Loudness OFF";
        wchar_t oldCaption[128]{};GetWindowTextW(s.loudnessButton,oldCaption,128);
        if(I18n::Text(caption)!=oldCaption)SetWindowTextW(s.loudnessButton,caption);
        wchar_t label[160]{};
        if(available)swprintf_s(label,L"Windows %d%% | Ref %.1f dB | %d%%",static_cast<int>(scalar*100+.5f),
            s.settings.loudness.referenceDb.load(),static_cast<int>(s.settings.loudness.strength.load()*100+.5f));
        else wcscpy_s(label,L"Loudness: volume unavailable");
        wchar_t previous[160]{};GetWindowTextW(s.loudnessStatus,previous,160);
        if(I18n::Text(label)!=previous)SetWindowTextW(s.loudnessStatus,label);
    }

    void UpdateDelayLabels(GuiState& s) {
        for(int band=0;band<3;++band) {
            wchar_t text[64]{};const double ms=s.settings.delayMs[band].load();
            swprintf_s(text,L"%d mm",-static_cast<int>(std::round(ms*343.0)));
            SetWindowTextW(s.delayValues[band],text);
        }
        SetWindowTextW(s.delayUnits,L"Delay: mm");
    }

    void RestoreWindow(HWND hwnd) {
        ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd);
    }

    NOTIFYICONDATAW TrayData(const GuiState& s) {
        NOTIFYICONDATAW data{};
        data.cbSize=sizeof(data);data.hWnd=s.trayWindow;data.uID=TrayIconId;
        data.uFlags=NIF_ICON|NIF_MESSAGE|NIF_TIP|NIF_SHOWTIP;
        data.uCallbackMessage=WM_TRAY;data.hIcon=Studio::LogoIcon();
        const std::wstring tip=L"Aureon Virtual Xover\n"+I18n::Text(s.statusText);
        wcsncpy_s(data.szTip,tip.c_str(),_TRUNCATE);
        return data;
    }

    bool AddTrayIcon(HWND hwnd,GuiState& s) {
        if(s.trayAdded) return true;
        s.trayWindow=hwnd;
        auto data=TrayData(s);
        s.trayAdded=Shell_NotifyIconW(NIM_ADD,&data)!=FALSE;
        if(s.trayAdded) {
            data.uVersion=NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION,&data);
        }
        return s.trayAdded;
    }

    void RemoveTrayIcon(GuiState& s) {
        if(s.trayAdded) {auto data=TrayData(s);Shell_NotifyIconW(NIM_DELETE,&data);}
        s.trayAdded=false;
    }

    bool HideToTray(HWND hwnd,GuiState& s) {
        if(!AddTrayIcon(hwnd,s)) return false;
        ShowWindow(hwnd,SW_HIDE);
        return true;
    }

    void SetEngineStatus(GuiState& s, EngineStatus state, const wchar_t* text)
    {
        const bool changed = s.engineStatus != state || s.statusText != text;
        s.engineStatus = state;
        if (s.statusText != text) {
            s.statusText = text;
            SetWindowTextW(s.status, text);
        }
        if (changed) InvalidateRect(s.status, nullptr, TRUE);
        if(changed && s.trayAdded) {
            auto data=TrayData(s);data.uFlags=NIF_TIP|NIF_SHOWTIP;
            Shell_NotifyIconW(NIM_MODIFY,&data);
        }
    }

    LRESULT CALLBACK CrossoverWheelProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                       UINT_PTR subclassId, DWORD_PTR)
    {
        // Native horizontal trackbars decrease on wheel-up; reverse only the wheel.
        if (msg == WM_MOUSEWHEEL)
            wp = MAKEWPARAM(LOWORD(wp), -static_cast<short>(HIWORD(wp)));
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(hwnd, CrossoverWheelProc, subclassId);
        return DefSubclassProc(hwnd, msg, wp, lp);
    }

    HWND AddControl(
        HWND parent,
        const wchar_t* type,
        const wchar_t* text,
        DWORD style,
        int x, int y, int w, int h,
        int id = 0
    )
    {
        const bool group=wcscmp(type,L"BUTTON")==0 && (style&BS_TYPEMASK)==BS_GROUPBOX;
        if (wcscmp(type, L"BUTTON") == 0 && ((style & BS_TYPEMASK) == BS_PUSHBUTTON || group))
            style = (style & ~BS_TYPEMASK) | BS_OWNERDRAW;
        HWND control = CreateWindowExW(
            0, type, text,
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | (group ? 0 : WS_TABSTOP) | style,
            x, y, w, h,
            parent,
            reinterpret_cast<HMENU>(
                static_cast<INT_PTR>(id)
            ),
            GetModuleHandleW(nullptr),
            nullptr
        );
        if(group) SetPropW(control,L"StudioGroup",reinterpret_cast<HANDLE>(1));
        Studio::Style(control);
        if (wcscmp(type, TRACKBAR_CLASSW) == 0 &&
            (id == ID_FREQ || id == ID_LOW_FREQ || id == ID_SLOPE || id == ID_LOW_SLOPE ||
             id == ID_LOW || id == ID_MID || id == ID_HIGH ||
             id == ID_TILT || id == ID_LIMIT_LEVEL || id == ID_SUB_FREQ ||
             id == ID_LOUDNESS_STRENGTH ||
             (id >= ID_DELAY_BASE && id < ID_DELAY_BASE + 3)))
            SetWindowSubclass(control, CrossoverWheelProc, 1, 0);
        auto* state = reinterpret_cast<GuiState*>(GetWindowLongPtrW(parent, GWLP_USERDATA));
        if (state) state->placements.push_back({control,x,y,w,h});
        return control;
    }

    void LayoutStudio(HWND hwnd, GuiState& s) {
        RECT r{}; GetClientRect(hwnd,&r);
        const double sx = r.right / 1180.0, sy = r.bottom / 828.0;
        HFONT font=Studio::Font(std::max(11,static_cast<int>(14*std::min(sx,sy))));
        // Compact PEQ cards free 30 logical pixels above the lower controls.
        for (const auto& item:s.placements) {
            MoveWindow(item.control,static_cast<int>(item.x*sx),static_cast<int>((item.y>=521?item.y-30:item.y)*sy),
                static_cast<int>(item.width*sx),static_cast<int>(item.height*sy),TRUE);
            const HFONT itemFont = item.control == s.versionLabel
                ? Studio::Font(std::max(10,static_cast<int>(11*std::min(sx,sy)))) : font;
            if(reinterpret_cast<HFONT>(SendMessageW(item.control,WM_GETFONT,0,0))!=itemFont)
                SendMessageW(item.control,WM_SETFONT,reinterpret_cast<WPARAM>(itemFont),TRUE);
        }
        // The decorative cards and controls are siblings. Keep the opaque
        // cards behind the sliders, checkboxes and routing combos they frame.
        for(const auto& item:s.placements)
            if(GetPropW(item.control,L"StudioGroup"))
                SetWindowPos(item.control,HWND_BOTTOM,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    }


    std::wstring ConfigPath()
    {
        wchar_t* env = nullptr;
        size_t len = 0;
        _wdupenv_s(&env, &len, L"LOCALAPPDATA");
        std::wstring root = env ? env : L".";
        free(env);
        auto dir = std::filesystem::path(root) / L"UniversalAudioDSP";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return (dir / L"settings.ini").wstring();
    }

    std::wstring ReadIni(const std::wstring& path, const wchar_t* section,
                         const wchar_t* key, const wchar_t* fallback = L"")
    {
        wchar_t buffer[4096]{};
        GetPrivateProfileStringW(section, key, fallback, buffer, 4096, path.c_str());
        return buffer;
    }

    int ReadInt(const std::wstring& path, const wchar_t* section,
                const wchar_t* key, int fallback)
    {
        return GetPrivateProfileIntW(section, key, fallback, path.c_str());
    }

    void WriteIni(const std::wstring& path, const wchar_t* section,
                  const wchar_t* key, const std::wstring& value)
    {
        WritePrivateProfileStringW(section, key, value.c_str(), path.c_str());
    }

    void SaveSettings(GuiState& s)
    {
        if (s.initializing || s.configPath.empty()) return;
        auto writeInt = [&](const wchar_t* section, const wchar_t* key, int value) {
            WriteIni(s.configPath, section, key, std::to_wstring(value));
        };
        writeInt(L"Application", L"ConfigVersion", 3);
        writeInt(L"UI",L"DayMode",Studio::DayMode?1:0);
        writeInt(L"Startup", L"AutoStartDSP", s.settings.autoStart.load() ? 1 : 0);
        writeInt(L"Audio", L"SampleRate", static_cast<int>(s.settings.sampleRate.load()));
        WriteIni(s.configPath, L"Audio", L"SampleRateMode",
                 s.settings.sampleRate.load() == 0 ? L"Auto" : L"Manual");
        writeInt(L"Audio", L"Channels", 2);
        WriteIni(s.configPath, L"Audio", L"InputDeviceId", s.savedInputId);
        WriteIni(s.configPath, L"Audio", L"OutputDeviceId", s.savedOutputId);
        writeInt(L"Crossover", L"Enabled", 1);
        writeInt(L"Crossover", L"Slope", s.settings.crossoverSlope.load());
        writeInt(L"Crossover", L"LowSlope", s.settings.lowCrossoverSlope.load());
        writeInt(L"Crossover", L"SubMono", s.settings.subMono.load()?1:0);
        writeInt(L"Crossover", L"Bands", s.settings.bands.load());
        writeInt(L"Crossover", L"LowFrequency", static_cast<int>(s.settings.lowFrequency.load()));
        writeInt(L"Crossover", L"HighRoute", s.settings.highRoute.load());
        writeInt(L"Crossover", L"MidRoute", s.settings.midRoute.load());
        writeInt(L"Crossover", L"LowRoute", s.settings.lowRoute.load());
        writeInt(L"Crossover", L"MidGainDb", static_cast<int>(s.settings.midGainDb.load()));
        writeInt(L"Crossover", L"MidMute", s.settings.midMute.load() ? 1 : 0);
        writeInt(L"Crossover", L"Frequency", static_cast<int>(s.settings.frequency.load()));
        writeInt(L"Crossover", L"LowGainDb", static_cast<int>(s.settings.lowGainDb.load()));
        writeInt(L"Crossover", L"HighGainDb", static_cast<int>(s.settings.highGainDb.load()));
        writeInt(L"Crossover", L"LowMute", s.settings.lowMute.load() ? 1 : 0);
        writeInt(L"Crossover", L"HighMute", s.settings.highMute.load() ? 1 : 0);
        writeInt(L"Tilt",L"GainDb10",static_cast<int>(std::round(s.settings.tiltDb.load()*10)));
        WriteIni(s.configPath,L"FIR",L"Path",s.firPath);
        writeInt(L"FIR",L"Measurement",s.firMode==Fir::Mode::Measurement?1:0);
        writeInt(L"FIR",L"Enabled",s.settings.firEnabled.load()?1:0);
        writeInt(L"Protection",L"Subsonic",s.settings.protection.subsonic?1:0);
        writeInt(L"Protection",L"CutoffHz",static_cast<int>(s.settings.protection.cutoff.load()));
        writeInt(L"Protection",L"Limiter",s.settings.protection.limiter?1:0);
        writeInt(L"Protection",L"CeilingDb10",static_cast<int>(std::round(s.settings.protection.ceilingDb.load()*10)));
        writeInt(L"Loudness",L"Enabled",s.settings.loudness.enabled.load()?1:0);
        writeInt(L"Loudness",L"Strength",static_cast<int>(s.settings.loudness.strength.load()*100+.5f));
        writeInt(L"Loudness",L"ReferenceDb10",static_cast<int>(std::round(s.settings.loudness.referenceDb.load()*10)));
        const wchar_t* delayKeys[]={L"LowMm",L"MidMm",L"HighMm"};
        for(int band=0;band<3;++band)writeInt(L"Delay",delayKeys[band],-static_cast<int>(std::round(s.settings.delayMs[band].load()*343.0)));
        SaveEqualizerSettings(s.settings.equalizer, s.configPath);
    }

    void LoadSettings(GuiState& s)
    {
        s.configPath = ConfigPath();
        // Migrate existing settings.ini beside EXE on first launch.
        if (!std::filesystem::exists(s.configPath)) {
            wchar_t exe[MAX_PATH]{};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            auto oldPath = std::filesystem::path(exe).parent_path() / L"settings.ini";
            std::error_code ec;
            if (std::filesystem::exists(oldPath))
                std::filesystem::copy_file(oldPath, s.configPath, ec);
        }
        s.configLoaded = std::filesystem::exists(s.configPath);
        Studio::SetDayMode(ReadInt(s.configPath,L"UI",L"DayMode",0)!=0);
        wchar_t locale[LOCALE_NAME_MAX_LENGTH]{};GetUserDefaultLocaleName(locale,LOCALE_NAME_MAX_LENGTH);
        std::wstring defaultLanguage(locale);defaultLanguage=defaultLanguage.substr(0,defaultLanguage.find(L'-'));
        I18n::Select(ReadIni(s.configPath,L"UI",L"Language",defaultLanguage.c_str()));
        s.savedInputId = ReadIni(s.configPath, L"Audio", L"InputDeviceId");
        s.savedOutputId = ReadIni(s.configPath, L"Audio", L"OutputDeviceId");
        const auto mode = ReadIni(s.configPath, L"Audio", L"SampleRateMode", L"Auto");
        const int rate = ReadInt(s.configPath, L"Audio", L"SampleRate", 0);
        s.settings.sampleRate.store(mode == L"Manual" ? static_cast<unsigned int>(std::max(0, rate)) : 0);
        const int slope=ReadInt(s.configPath,L"Crossover",L"Slope",24);
        s.settings.crossoverSlope.store(slope>=12 && slope<=48 && slope%6==0?std::min(48,((slope+6)/12)*12):24);
        const int lowSlope=ReadInt(s.configPath,L"Crossover",L"LowSlope",s.settings.crossoverSlope.load());
        s.settings.lowCrossoverSlope.store(lowSlope>=12 && lowSlope<=48 && lowSlope%12==0?lowSlope:s.settings.crossoverSlope.load());
        s.settings.subMono=ReadInt(s.configPath,L"Crossover",L"SubMono",0)!=0;
        const int savedBands=ReadInt(s.configPath,L"Crossover",L"Bands",2);
        s.settings.bands.store(savedBands==TwoAndHalfWay?TwoAndHalfWay:savedBands==0?0:savedBands==3?3:2);
        s.settings.lowFrequency.store(static_cast<double>(std::clamp(ReadInt(s.configPath, L"Crossover", L"LowFrequency", 350), 80, 1000)));
        s.settings.highRoute.store(std::clamp(ReadInt(s.configPath, L"Crossover", L"HighRoute", 1), -1, 3));
        s.settings.midRoute.store(std::clamp(ReadInt(s.configPath, L"Crossover", L"MidRoute", 2), -1, 3));
        s.settings.lowRoute.store(std::clamp(ReadInt(s.configPath, L"Crossover", L"LowRoute", 0), -1, 3));
        s.settings.midGainDb.store(static_cast<double>(std::clamp(ReadInt(s.configPath, L"Crossover", L"MidGainDb", 0), -12, 0)));
        s.settings.midMute.store(ReadInt(s.configPath, L"Crossover", L"MidMute", 0) != 0);
        s.settings.frequency.store(static_cast<double>(std::clamp(ReadInt(s.configPath, L"Crossover", L"Frequency", 2500), 500, 8000)));
        s.settings.lowGainDb.store(static_cast<double>(std::clamp(ReadInt(s.configPath, L"Crossover", L"LowGainDb", 0), -12, 0)));
        s.settings.highGainDb.store(static_cast<double>(std::clamp(ReadInt(s.configPath, L"Crossover", L"HighGainDb", 0), -12, 0)));
        s.settings.lowMute.store(ReadInt(s.configPath, L"Crossover", L"LowMute", 0) != 0);
        s.settings.highMute.store(ReadInt(s.configPath, L"Crossover", L"HighMute", 0) != 0);
        s.settings.autoStart.store(ReadInt(s.configPath, L"Startup", L"AutoStartDSP", 1) != 0);
        s.settings.tiltDb=std::clamp(ReadInt(s.configPath,L"Tilt",L"GainDb10",0),-30,30)/10.0;
        s.firPath=ReadIni(s.configPath,L"FIR",L"Path");
        s.firMode=ReadInt(s.configPath,L"FIR",L"Measurement",0)==1?Fir::Mode::Measurement:Fir::Mode::Correction;
        s.settings.firEnabled=ReadInt(s.configPath,L"FIR",L"Enabled",1)!=0;
        if(!s.firPath.empty()) {
            try {s.settings.firProfile=Fir::LoadWav(s.firPath,s.firMode);}
            catch(const std::exception& error) {
                const std::string message=error.what();
                s.firLoadError=L"FIR restore failed: "+std::wstring(message.begin(),message.end());
                s.allowAutoStart=false; // Do not silently start without the saved correction.
            }
        }
        s.settings.protection.subsonic=ReadInt(s.configPath,L"Protection",L"Subsonic",0)!=0;
        s.settings.protection.cutoff=static_cast<double>(std::clamp(ReadInt(s.configPath,L"Protection",L"CutoffHz",20),10,50));
        s.settings.protection.limiter=ReadInt(s.configPath,L"Protection",L"Limiter",0)!=0;
        s.settings.protection.ceilingDb=std::clamp(ReadInt(s.configPath,L"Protection",L"CeilingDb10",-10),-120,0)/10.0;
        s.settings.loudness.enabled=ReadInt(s.configPath,L"Loudness",L"Enabled",0)!=0;
        s.settings.loudness.strength=std::clamp(ReadInt(s.configPath,L"Loudness",L"Strength",50),0,100)/100.0;
        s.settings.loudness.referenceDb=std::clamp(ReadInt(s.configPath,L"Loudness",L"ReferenceDb10",-200),-1200,240)/10.0;
        const wchar_t* delayKeys[]={L"LowMm",L"MidMm",L"HighMm"};
        const wchar_t* legacyKeys[]={L"Low100",L"Mid100",L"High100"};
        for(int band=0;band<3;++band) {
            const int legacy=-static_cast<int>(std::round(std::clamp(ReadInt(s.configPath,L"Delay",legacyKeys[band],0),0,1000)*3.43));
            const int mm=std::clamp(ReadInt(s.configPath,L"Delay",delayKeys[band],legacy),-50,0);
            s.settings.delayMs[band]=-mm/343.0;
        }
        LoadEqualizerSettings(s.settings.equalizer, s.configPath);
    }

    bool SelectDeviceId(HWND combo, const std::vector<DeviceEntry>& entries,
                        const std::wstring& id)
    {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].id == id) {
                SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
                return true;
            }
        return false;
    }

    void UpdateLabels(GuiState& s)
    {
        wchar_t text[64];

        const int freq = static_cast<int>(
            SendMessageW(
                s.freqSlider, TBM_GETPOS, 0, 0
            )
        );

        swprintf_s(text, L"%d Hz", freq);
        SetWindowTextW(s.freqValue, text);

        const int low = static_cast<int>(
            SendMessageW(
                s.lowSlider, TBM_GETPOS, 0, 0
            )
        );

        swprintf_s(text, L"%d dB", low);
        SetWindowTextW(s.lowValue, text);

        const int high = static_cast<int>(
            SendMessageW(
                s.highSlider, TBM_GETPOS, 0, 0
            )
        );

        swprintf_s(text, L"%d dB", high);
        SetWindowTextW(s.highValue, text);

        s.settings.frequency.store(static_cast<double>(freq));
        if (s.lowFreqSlider) {
            const int lowFreq = static_cast<int>(SendMessageW(s.lowFreqSlider, TBM_GETPOS, 0, 0));
            swprintf_s(text, L"%d Hz", lowFreq);
            SetWindowTextW(s.lowFreqValue, text);
            const int safeLow = (HasMidOutput(s.settings.bands.load())) ? std::min(lowFreq, std::max(80, freq-50)) : lowFreq;
            if (safeLow != lowFreq) SendMessageW(s.lowFreqSlider, TBM_SETPOS, TRUE, safeLow);
            s.settings.lowFrequency.store(static_cast<double>(safeLow));
        }
        if (s.midSlider) {
            const int mid = static_cast<int>(SendMessageW(s.midSlider, TBM_GETPOS, 0, 0));
            swprintf_s(text, L"%d dB", mid);
            SetWindowTextW(s.midValue, text);
            s.settings.midGainDb.store(static_cast<double>(mid));
        }

        s.settings.lowGainDb.store(
            static_cast<double>(low)
        );

        s.settings.highGainDb.store(
            static_cast<double>(high)
        );
        SaveSettings(s);
    }

    std::vector<DeviceEntry> EnumerateDevices(EDataFlow flow)
    {
        using Microsoft::WRL::ComPtr;
        std::vector<DeviceEntry> devices;
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) return devices;
        ComPtr<IMMDeviceCollection> collection;
        if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)))
            return devices;
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i)
        {
            ComPtr<IMMDevice> device;
            if (FAILED(collection->Item(i, &device))) continue;
            LPWSTR id = nullptr;
            if (FAILED(device->GetId(&id))) continue;
            DeviceEntry entry;
            entry.id = id;
            CoTaskMemFree(id);
            ComPtr<IPropertyStore> props;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props)))
            {
                PROPVARIANT name;
                PropVariantInit(&name);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &name)) &&
                    name.vt == VT_LPWSTR && name.pwszVal)
                    entry.name = name.pwszVal;
                PropVariantClear(&name);
            }
            if (entry.name.empty()) entry.name = entry.id;
            devices.push_back(std::move(entry));
        }
        return devices;
    }

    struct EndpointFormat
    {
        bool valid = false;
        unsigned rate = 0;
        unsigned channels = 0;
        unsigned containerBits = 0;
        unsigned validBits = 0;
        bool isFloat = false;
        unsigned mixRate = 0;
        unsigned propertyRate = 0;
        bool propertyAvailable = false;
        std::wstring error;
    };

    EndpointFormat QueryEndpointFormat(const std::wstring& id)
    {
        using Microsoft::WRL::ComPtr;
        EndpointFormat info;
        if (id.empty()) { info.error = L"No device selected"; return info; }
        ComPtr<IMMDeviceEnumerator> enumerator;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
        if (FAILED(hr)) { info.error = L"Enumerator unavailable"; return info; }
        ComPtr<IMMDevice> device;
        hr = enumerator->GetDevice(id.c_str(), &device);
        if (FAILED(hr)) { info.error = L"Device unavailable"; return info; }
        // The endpoint's persisted Windows "Default Format" can change before
        // GetMixFormat() reflects it in an already running process.
        ComPtr<IPropertyStore> properties;
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(properties->GetValue(kAudioEngineDeviceFormat, &pv)) &&
                pv.vt == VT_BLOB && pv.blob.pBlobData &&
                pv.blob.cbSize >= sizeof(WAVEFORMATEX)) {
                const auto* wf = reinterpret_cast<const WAVEFORMATEX*>(pv.blob.pBlobData);
                info.propertyRate = wf->nSamplesPerSec;
                info.propertyAvailable = true;
            }
            PropVariantClear(&pv);
        }
        ComPtr<IAudioClient> client;
        hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
            reinterpret_cast<void**>(client.GetAddressOf()));
        if (FAILED(hr)) { info.error = L"Audio client unavailable"; return info; }
        WAVEFORMATEX* format = nullptr;
        hr = client->GetMixFormat(&format);
        if (FAILED(hr) || !format) { info.error = L"GetMixFormat failed"; return info; }
        info.rate = format->nSamplesPerSec;
        info.mixRate = info.rate;
        info.channels = format->nChannels;
        info.containerBits = format->wBitsPerSample;
        info.validBits = info.containerBits;
        info.isFloat = format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
            format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
        {
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
            if (ext->Samples.wValidBitsPerSample > 0)
                info.validBits = ext->Samples.wValidBitsPerSample;
            info.isFloat = IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
        }
        info.valid = true;
        CoTaskMemFree(format);
        return info;
    }

    std::wstring FormatDescription(const EndpointFormat& f)
    {
        if (!f.valid) return f.error;
        const std::wstring rateText = (f.propertyAvailable && f.propertyRate != f.mixRate)
            ? (L"Windows " + std::to_wstring(f.propertyRate) + L" / Mix " +
               std::to_wstring(f.mixRate) + L" Hz | ")
            : (std::to_wstring(f.rate) + L" Hz | ");
        return rateText +
            std::to_wstring(f.channels) + L" ch | " +
            (f.isFloat ? L"Float" : L"PCM/other") +
            std::to_wstring(f.containerBits) +
            (f.validBits != f.containerBits ?
                (L" (valid " + std::to_wstring(f.validBits) + L" bit)") : L"");
    }

    void AdaptOutputUi(GuiState& s);

    void UpdateFormatPanel(GuiState& s)
    {
        if (!s.inputFormat || !s.outputFormat || !s.formatStatus) return;
        const int in = static_cast<int>(SendMessageW(s.inputCombo, CB_GETCURSEL, 0, 0));
        const int out = static_cast<int>(SendMessageW(s.outputCombo, CB_GETCURSEL, 0, 0));
        const std::wstring inputId = in >= 0 && static_cast<size_t>(in) < s.inputs.size()
            ? s.inputs[in].id : L"";
        const std::wstring outputId = out >= 0 && static_cast<size_t>(out) < s.outputs.size()
            ? s.outputs[out].id : L"";
        const auto a = QueryEndpointFormat(inputId);
        const auto b = QueryEndpointFormat(outputId);
        s.lastInputRate = a.propertyAvailable ? a.propertyRate : a.rate;
        s.lastOutputRate = b.propertyAvailable ? b.propertyRate : b.rate;
        s.lastInputMixRate = a.mixRate;
        s.lastOutputMixRate = b.mixRate;
        if (s.equalizerPanel && b.valid) SetEqualizerSampleRate(s.equalizerPanel, b.rate);
        const unsigned channels = b.valid ? b.channels : 0;
        if (channels != s.lastOutputChannels) s.routingNotice.clear();
        s.lastOutputChannels = channels;
        AdaptOutputUi(s);
        SetWindowTextW(s.inputFormat, FormatDescription(a).c_str());
        SetWindowTextW(s.outputFormat, FormatDescription(b).c_str());
        std::wstring status;
        if (!a.valid || !b.valid)
            status = L"Status: cannot read one or both endpoint formats";
        else if ((a.propertyAvailable && a.propertyRate != a.mixRate) ||
                 (b.propertyAvailable && b.propertyRate != b.mixRate))
            status = L"Windows default format changed; WASAPI mix not refreshed yet. Restart stream/device.";
        else if (a.rate > b.rate)
            status = I18n::Current()==1?L"\u0427\u0430\u0441\u0442\u043e\u0442\u0430 \u0432\u044b\u0445\u043e\u0434\u0430 \u043d\u0438\u0436\u0435 \u0432\u0445\u043e\u0434\u0430: downsampling OFF":L"Output rate is below input rate: downsampling OFF";
        else if (a.channels != 2 || (s.settings.bands.load()==0 ? (b.channels<2 || b.channels>8 || b.channels%2!=0) : (b.channels != 4 && b.channels != 8)) || (HasMidOutput(s.settings.bands.load()) && b.channels!=8) || !a.isFloat || !b.isFloat ||
                 a.containerBits != 32 || b.containerBits != 32 ||
                 a.rate < 44100 || a.rate > 192000 || b.rate < 44100 || b.rate > 192000)
            status = L"Unsupported by current bridge: requires input 2ch / output 4ch or 8ch Float32 (3-way: 8ch)";
        else if (s.settings.sampleRate.load() && s.settings.sampleRate.load() != b.rate)
            status = L"Manual rate differs from Windows mix rate";
        else if(a.rate < b.rate)
            status = L"Upsampling: " + std::to_wstring(a.rate) + L" -> " + std::to_wstring(b.rate) + L" Hz (WASAPI HQ)";
        else
            status = L"Compatible: DSP can use " + std::to_wstring(b.rate) + L" Hz";
        if (!s.routingNotice.empty()) status += L"\n" + s.routingNotice;
        SetWindowTextW(s.formatStatus, status.c_str());
    }

    void RefreshDevices(GuiState& s)
    {
        if ((s.starting && !s.failed.load()) || s.settings.running.load()) return;
        auto previous = [](HWND combo, const std::vector<DeviceEntry>& entries) {
            int index = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
            return index >= 0 && static_cast<size_t>(index) < entries.size()
                ? entries[index].id : std::wstring{};
        };
        const auto oldInput = s.inputs.empty() ? s.savedInputId : previous(s.inputCombo, s.inputs);
        const auto oldOutput = s.outputs.empty() ? s.savedOutputId : previous(s.outputCombo, s.outputs);
        s.inputs = EnumerateDevices(eCapture);
        s.outputs = EnumerateDevices(eRender);
        auto fill = [](HWND combo, const std::vector<DeviceEntry>& entries,
                       const std::wstring& oldId, const wchar_t* preferred) {
            SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            int chosen = -1;
            for (size_t i = 0; i < entries.size(); ++i)
            {
                SendMessageW(combo, CB_ADDSTRING, 0,
                    reinterpret_cast<LPARAM>(entries[i].name.c_str()));
                if (entries[i].id == oldId) chosen = static_cast<int>(i);
            }
            if (chosen < 0)
                for (size_t i = 0; i < entries.size(); ++i)
                    if (entries[i].name.find(preferred) != std::wstring::npos)
                    { chosen = static_cast<int>(i); break; }
            if (chosen < 0 && !entries.empty()) chosen = 0;
            if (chosen >= 0) SendMessageW(combo, CB_SETCURSEL, chosen, 0);
        };
        fill(s.inputCombo, s.inputs, oldInput, L"CABLE Output");
        fill(s.outputCombo, s.outputs, oldOutput, L"Realtek");
        UpdateFormatPanel(s);
    }


    bool FormatsReadyForDSP(GuiState& s)
    {
        const int in = static_cast<int>(SendMessageW(s.inputCombo, CB_GETCURSEL, 0, 0));
        const int out = static_cast<int>(SendMessageW(s.outputCombo, CB_GETCURSEL, 0, 0));
        if (in < 0 || out < 0 || static_cast<size_t>(in) >= s.inputs.size() ||
            static_cast<size_t>(out) >= s.outputs.size()) return false;
        const auto a = QueryEndpointFormat(s.inputs[in].id);
        const auto b = QueryEndpointFormat(s.outputs[out].id);
        if (!a.valid || !b.valid || a.rate > b.rate || a.rate < 44100 || a.rate > 192000 || b.rate < 44100 || b.rate > 192000 ||
            a.channels != 2 || (s.settings.bands.load()==0 ? (b.channels<2 || b.channels>8 || b.channels%2!=0) : (b.channels != 4 && b.channels != 8)) || (HasMidOutput(s.settings.bands.load()) && b.channels!=8) || !a.isFloat || !b.isFloat ||
            a.containerBits != 32 || b.containerBits != 32) return false;
        if ((a.propertyAvailable && a.propertyRate != a.mixRate) ||
            (b.propertyAvailable && b.propertyRate != b.mixRate)) return false;
        const unsigned requested = s.settings.sampleRate.load();
        return requested == 0 || requested == b.rate;
    }

    // COM notifications only set a flag. WASAPI and Win32 operations stay on GUI thread.
    class EndpointNotifications final : public IMMNotificationClient
    {
    public:
        explicit EndpointNotifications(std::atomic<unsigned>& events) : events_(events) {}
        STDMETHODIMP QueryInterface(REFIID iid, void** result) override {
            if (!result) return E_POINTER;
            *result = nullptr;
            if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
                *result = static_cast<IMMNotificationClient*>(this);
                AddRef();
                return S_OK;
            }
            return E_NOINTERFACE;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
        STDMETHODIMP_(ULONG) Release() override {
            const ULONG n = --refs_;
            if (!n) delete this;
            return n;
        }
        STDMETHODIMP OnDeviceStateChanged(LPCWSTR, DWORD) override { Notify(); return S_OK; }
        STDMETHODIMP OnDeviceAdded(LPCWSTR) override { Notify(); return S_OK; }
        STDMETHODIMP OnDeviceRemoved(LPCWSTR) override { Notify(); return S_OK; }
        STDMETHODIMP OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { Notify(); return S_OK; }
        STDMETHODIMP OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { Notify(); return S_OK; }
    private:
        void Notify() { events_.fetch_add(1, std::memory_order_relaxed); }
        std::atomic<ULONG> refs_{1};
        std::atomic<unsigned>& events_;
    };

    void StopAudio(GuiState& s, bool manual = true)
    {
        if (manual) s.wantRunning = false;
        s.settings.stopRequested.store(true);
        if (s.audioThread.joinable()) s.audioThread.join();
        s.starting = false;
        EnableWindow(s.inputCombo, TRUE);
        EnableWindow(s.outputCombo, TRUE);
        EnableWindow(s.rateCombo, TRUE);
        EnableWindow(s.bandCombo, TRUE);
        for(int id:{ID_FIR_LOAD,ID_FIR_MEASURE,ID_FIR_CLEAR})EnableWindow(GetDlgItem(GetParent(s.bandCombo),id),TRUE);
        for (HWND h:s.routeCombo) EnableWindow(h,TRUE);
        SetEngineStatus(s, EngineStatus::Stopped, L"DSP stopped");
    }

    void StartAudio(HWND hwnd, GuiState& s)
    {
        if ((s.starting && !s.failed.load()) || s.settings.running.load()) return;
        if(!s.firLoadError.empty()) {
            const auto message=s.firLoadError+L"\nLoad the FIR WAV again or use Clear FIR to continue.";
            MessageBoxW(hwnd,message.c_str(),L"FIR WAV",MB_OK|MB_ICONERROR);return;
        }
        StopAudio(s, false);
        UpdateFormatPanel(s);
        const int in = static_cast<int>(SendMessageW(s.inputCombo, CB_GETCURSEL, 0, 0));
        const int out = static_cast<int>(SendMessageW(s.outputCombo, CB_GETCURSEL, 0, 0));
        if (in < 0 || out < 0 || static_cast<size_t>(in) >= s.inputs.size() ||
            static_cast<size_t>(out) >= s.outputs.size())
        {
            I18n::Message(hwnd, L"Choose input and output devices.", L"DSP", MB_ICONWARNING);
            return;
        }
        if (!FormatsReadyForDSP(s)) {
            UpdateFormatPanel(s);
            I18n::Message(hwnd, L"Input/output formats are not ready or do not match. See Audio format diagnostics.",
                        L"Universal Audio DSP", MB_OK | MB_ICONWARNING);
            return;
        }
        {
            const int r[3]={s.settings.highRoute.load(),s.settings.midRoute.load(),s.settings.lowRoute.load()};
            const bool three=HasMidOutput(s.settings.bands.load());
            if (s.settings.bands.load()!=0 && ((r[0]>=0 && r[0]==r[2]) || (three && ((r[0]>=0 && r[0]==r[1]) || (r[1]>=0 && r[1]==r[2]))))) {
                I18n::Message(hwnd,L"Output jacks must be unique for each active band.",L"Routing",MB_ICONWARNING);
                return;
            }
            const auto fmt=QueryEndpointFormat(s.outputs[out].id);
            if (s.settings.bands.load()!=0 && fmt.channels==4 && (r[0]>1 || r[2]>1)) {
                I18n::Message(hwnd,L"Selected jack requires 7.1 output.",L"Routing",MB_ICONWARNING);
                return;
            }
        }
        s.settings.captureDeviceId = s.inputs[in].id;
        s.settings.renderDeviceId = s.outputs[out].id;
        s.savedInputId = s.settings.captureDeviceId;
        s.savedOutputId = s.settings.renderDeviceId;
        SaveSettings(s);
        s.settings.stopRequested.store(false);
        s.wantRunning = true;
        s.failed.store(false);
        s.errorShown = false;
        { std::lock_guard<std::mutex> lock(s.errorMutex); s.error.clear(); }
        s.starting = true;
        EnableWindow(s.inputCombo, FALSE);
        EnableWindow(s.outputCombo, FALSE);
        EnableWindow(s.rateCombo, FALSE);
        EnableWindow(s.bandCombo, FALSE);
        for(int id:{ID_FIR_LOAD,ID_FIR_MEASURE,ID_FIR_CLEAR})EnableWindow(GetDlgItem(hwnd,id),FALSE);
        for (HWND h:s.routeCombo) EnableWindow(h,FALSE);
        SetEngineStatus(s, EngineStatus::Starting, L"Audio engine starting...");
        s.audioThread = std::thread([&s]() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (FAILED(hr))
            {
                { std::lock_guard<std::mutex> lock(s.errorMutex);
                  s.error = "CoInitializeEx failed: " + std::to_string(static_cast<unsigned long>(hr)); }
                s.failed.store(true);
                return;
            }
            try { RunAudioBridge(s.settings); }
            catch (const std::exception& e)
            {
                { std::lock_guard<std::mutex> lock(s.errorMutex); s.error = e.what(); }
                s.failed.store(true);
            }
            CoUninitialize();
        });
    }

    const wchar_t* RouteNames[4] = {
        L"Green - Front L/R", L"Black - Rear L/R",
        L"Gray - Side L/R", L"Orange - Center/LFE (check!)"
    };

    void RefreshRoutes(GuiState& s) {
        if (s.updatingRoutes) return;
        s.updatingRoutes = true;
        const int selected[3] = {s.settings.highRoute.load(), s.settings.midRoute.load(), s.settings.lowRoute.load()};
        for (int b=0; b<3; ++b) {
            HWND combo = s.routeCombo[b];
            if (!combo) continue;
            SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            const int routeCount = s.lastOutputChannels == 4 ? 2 : s.lastOutputChannels == 8 ? 4 : 0;
            const auto none=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"Not routed"));
            SendMessageW(combo,CB_SETITEMDATA,none,-1);
            if(selected[b]<0)SendMessageW(combo,CB_SETCURSEL,none,0);
            for (int r=0; r<routeCount; ++r) {
                int row = static_cast<int>(SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(RouteNames[r])));
                SendMessageW(combo, CB_SETITEMDATA, row, r);
                if (selected[b]==r) SendMessageW(combo, CB_SETCURSEL, row, 0);
            }
        }
        s.updatingRoutes = false;
    }

    void UpdateBandUi(GuiState& s) {
        const bool three = HasMidOutput(s.settings.bands.load());
        SetWindowTextW(s.lowGroup,s.settings.bands.load()==3 && s.settings.subMono.load()?L"LOW / Sub (mono)":L"LOW / Woofer");
        for (HWND h : {s.delaySliders[1], s.delayValues[1], s.midGroup, s.midSlider, s.midValue, s.midMute, s.routeCombo[1], s.lowFreqSlider, s.lowFreqValue, s.lowFreqLabel, s.lowSlopeSlider, s.lowSlopeValue})
            if (h) {
                wchar_t cls[32]{};GetClassNameW(h,cls,32);
                if(wcscmp(cls,L"Static")!=0)
                    EnableWindow(h, three && (h != s.routeCombo[1] || (!s.starting && !s.settings.running.load())));
                InvalidateRect(h,nullptr,TRUE);
            }
        const bool crossover=s.settings.bands.load()!=0;
        for(HWND h:{s.freqSlider,s.slopeSlider,s.lowSlider,s.highSlider,s.delaySliders[0],s.delaySliders[2],
            GetDlgItem(GetParent(s.bandCombo),ID_LOW_MUTE),GetDlgItem(GetParent(s.bandCombo),ID_HIGH_MUTE)})
            if(h)EnableWindow(h,crossover);
        for(HWND h:s.routeCombo)if(h)EnableWindow(h,crossover && (h!=s.routeCombo[1] || three) && !s.starting && !s.settings.running.load());
        RefreshRoutes(s);
    }

    void AdaptOutputUi(GuiState& s) {
        // Routing is immutable while the audio worker is alive.
        if (s.initializing || s.starting || s.settings.running.load()) return;
        const OutputRouting before{s.settings.bands.load(),
            {s.settings.highRoute.load(), s.settings.midRoute.load(), s.settings.lowRoute.load()}};
        const auto after = AdaptOutputRouting(before, s.lastOutputChannels);
        s.settings.bands.store(after.bands);
        s.settings.highRoute.store(after.routes[0]);
        s.settings.midRoute.store(after.routes[1]);
        s.settings.lowRoute.store(after.routes[2]);
        const int modeCount = s.lastOutputChannels == 4 ? 2 : 5;
        if (SendMessageW(s.bandCombo, CB_GETCOUNT, 0, 0) != modeCount) {
            SendMessageW(s.bandCombo, CB_RESETCONTENT, 0, 0);
            SendMessageW(s.bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"OFF - full range"));
            SendMessageW(s.bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2-way (4 channels)"));
            if (modeCount == 5) {
                SendMessageW(s.bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"3-way (7.1 / 8 channels)"));
                SendMessageW(s.bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2-way + Sub (mono LOW)"));
            SendMessageW(s.bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2.5-way (7.1 / 8 channels)"));
            }
        }
        SendMessageW(s.bandCombo, CB_SETCURSEL, after.bands==TwoAndHalfWay?4:after.bands==0?0:HasMidOutput(after.bands)?(s.settings.subMono.load()?3:2):1, 0);
        if (before != after) {
            s.routingNotice = s.lastOutputChannels == 4
                ? std::wstring(L"Auto: 2-way; HIGH=") + (after.routes[0] == 0 ? L"Front" : L"Rear") +
                    L", LOW=" + (after.routes[2] == 0 ? L"Front" : L"Rear")
                : L"Auto: output routes adjusted to avoid conflicts.";
            SaveSettings(s);
        }
        UpdateBandUi(s);
    }

    LRESULT CALLBACK WindowProc(
        HWND hwnd,
        UINT msg,
        WPARAM wp,
        LPARAM lp
    )
    {
        auto* s = reinterpret_cast<GuiState*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA)
        );

        static const UINT taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
        if(taskbarCreated && msg==taskbarCreated && s) {
            s->trayAdded=false;
            if(!AddTrayIcon(hwnd,*s) && !IsWindowVisible(hwnd)) RestoreWindow(hwnd);
            return 0;
        }

        switch (msg)
        {
        case WM_NCCREATE:
        {
            auto* cs =
                reinterpret_cast<CREATESTRUCTW*>(lp);

            SetWindowLongPtrW(
                hwnd,
                GWLP_USERDATA,
                reinterpret_cast<LONG_PTR>(
                    cs->lpCreateParams
                )
            );

            return TRUE;
        }

        case WM_CREATE:
        {
            s = reinterpret_cast<GuiState*>(
                GetWindowLongPtrW(
                    hwnd, GWLP_USERDATA
                )
            );

            AddControl(hwnd, L"STATIC", L"AUREON VIRTUAL XOVER", 0, 20, 14, 280, 24);
            s->status = AddControl(hwnd, L"STATIC", L"", SS_CENTERIMAGE, 310, 10, 600, 28);
            SetEngineStatus(*s, EngineStatus::Stopped, L"DSP stopped - select devices and press Start");
            s->startButton = AddControl(hwnd, L"BUTTON", L"Start DSP", BS_PUSHBUTTON, 924, 10, 90, 30, ID_START_BUTTON);
            s->stopButton = AddControl(hwnd, L"BUTTON", L"Stop", BS_PUSHBUTTON, 1024, 10, 90, 30, ID_STOP_BUTTON);

            HWND exitHold=AddControl(hwnd,L"BUTTON",L"Exit",BS_OWNERDRAW,1130,8,34,34,ID_HOLD_EXIT);
            Studio::AttachExitHold(exitHold,ID_EXIT);

            // Shared processing row: crossover mode, tone, subsonic, limiter.
            AddControl(hwnd, L"STATIC", L"CROSSOVER", 0, 20, 524, 90, 22);
            s->bandCombo = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 110, 521, 225, 120, ID_BANDS);
            SendMessageW(s->bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"OFF - full range"));
            SendMessageW(s->bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2-way (4 channels)"));
            SendMessageW(s->bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"3-way (7.1 / 8 channels)"));
            SendMessageW(s->bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2-way + Sub (mono LOW)"));
            SendMessageW(s->bandCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"2.5-way (7.1 / 8 channels)"));
            s->slopeSlider=AddControl(hwnd,TRACKBAR_CLASSW,L"Crossover slope",TBS_NOTICKS,380,603,235,25,ID_SLOPE);
            SendMessageW(s->slopeSlider,TBM_SETRANGE,TRUE,MAKELPARAM(1,4));
            SendMessageW(s->slopeSlider,TBM_SETPAGESIZE,0,1);
            SendMessageW(s->slopeSlider,TBM_SETPOS,TRUE,s->settings.crossoverSlope.load()/12);
            s->slopeValue=AddControl(hwnd,L"STATIC",L"",0,624,606,110,20);
            const int slope=s->settings.crossoverSlope.load();
            SetWindowTextW(s->slopeValue,(L"LR "+std::to_wstring(slope)+L" dB/oct").c_str());
            s->lowSlopeSlider=AddControl(hwnd,TRACKBAR_CLASSW,L"LOW / MID slope",TBS_NOTICKS,20,603,235,25,ID_LOW_SLOPE);
            SendMessageW(s->lowSlopeSlider,TBM_SETRANGE,TRUE,MAKELPARAM(1,4));
            SendMessageW(s->lowSlopeSlider,TBM_SETPAGESIZE,0,1);
            s->lowSlopeValue=AddControl(hwnd,L"STATIC",L"",0,264,606,110,20);
            AddControl(hwnd, L"STATIC", L"MID-HIGH", 0, 380, 556, 300, 20);
            s->freqSlider = AddControl(hwnd, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 380, 578, 235, 25, ID_FREQ);
            s->freqValue = AddControl(hwnd, L"STATIC", L"", 0, 624, 581, 80, 20);
            s->lowFreqLabel = AddControl(hwnd, L"STATIC", L"LOW-MID", 0, 20, 556, 300, 20);
            s->lowFreqSlider = AddControl(hwnd, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 20, 578, 235, 25, ID_LOW_FREQ);
            s->lowFreqValue = AddControl(hwnd, L"STATIC", L"", 0, 264, 581, 80, 20);

            AddControl(hwnd, L"BUTTON", L"HIGH / Treble", BS_GROUPBOX, 488, 632, 224, 122);
            s->highSlider = AddControl(hwnd, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 496, 654, 145, 24, ID_HIGH);
            s->highValue = AddControl(hwnd, L"STATIC", L"", 0, 649, 658, 58, 20);
            AddControl(hwnd, L"BUTTON", L"Mute HIGH", BS_AUTOCHECKBOX, 498, 677, 150, 20, ID_HIGH_MUTE);
            s->routeCombo[0] = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 498, 727, 204, 150, ID_HIGH_ROUTE);
            s->midGroup = AddControl(hwnd, L"BUTTON", L"MID / Midrange", BS_GROUPBOX, 252, 632, 224, 122);
            s->midSlider = AddControl(hwnd, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 260, 654, 145, 24, ID_MID);
            s->midValue = AddControl(hwnd, L"STATIC", L"", 0, 413, 658, 58, 20);
            s->midMute = AddControl(hwnd, L"BUTTON", L"Mute MID", BS_AUTOCHECKBOX, 262, 677, 150, 20, ID_MID_MUTE);
            s->routeCombo[1] = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 262, 727, 204, 150, ID_MID_ROUTE);
            s->lowGroup=AddControl(hwnd, L"BUTTON", L"LOW / Woofer", BS_GROUPBOX, 16, 632, 224, 122);
            s->lowSlider = AddControl(hwnd, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 24, 654, 145, 24, ID_LOW);
            s->lowValue = AddControl(hwnd, L"STATIC", L"", 0, 177, 658, 58, 20);
            AddControl(hwnd, L"BUTTON", L"Mute LOW", BS_AUTOCHECKBOX, 26, 677, 150, 20, ID_LOW_MUTE);
            s->routeCombo[2] = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 26, 727, 204, 150, ID_LOW_ROUTE);
            s->signalFlow=AddControl(hwnd, L"STATIC", L"SIGNAL FLOW   Stereo input  >  Parametric EQ  >  Crossover  >  Output", 0, 20, 758, 560, 22);

            AddControl(hwnd, L"STATIC", L"AUDIO I/O", 0, 750, 549, 180, 22);
            AddControl(hwnd, L"STATIC", L"Input", 0, 750, 580, 45, 20);
            s->inputCombo = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 803, 575, 361, 220, ID_INPUT);
            AddControl(hwnd, L"STATIC", L"Output", 0, 750, 616, 50, 20);
            s->outputCombo = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 803, 611, 361, 220, ID_OUTPUT);
            AddControl(hwnd, L"STATIC", L"Rate", 0, 750, 652, 45, 20);
            s->rateCombo = AddControl(hwnd, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 803, 647, 210, 200, ID_RATE);
            AddControl(hwnd, L"BUTTON", L"Refresh devices", BS_PUSHBUTTON, 1024, 647, 140, 26, ID_REFRESH);
            const wchar_t* labels[] = { L"Auto (Windows mix)", L"44100 Hz", L"48000 Hz", L"88200 Hz", L"96000 Hz", L"176400 Hz", L"192000 Hz" };
            const unsigned rates[] = {0,44100,48000,88200,96000,176400,192000};
            LoadSettings(*s);
            SendMessageW(s->slopeSlider,TBM_SETPOS,TRUE,s->settings.crossoverSlope.load()/12);
            SendMessageW(s->lowSlopeSlider,TBM_SETPOS,TRUE,s->settings.lowCrossoverSlope.load()/12);
            SetWindowTextW(s->slopeValue,(L"LR "+std::to_wstring(s->settings.crossoverSlope.load())+L" dB/oct").c_str());
            SetWindowTextW(s->lowSlopeValue,(L"LR "+std::to_wstring(s->settings.lowCrossoverSlope.load())+L" dB/oct").c_str());
            Studio::LoadExitHoldColor(exitHold,s->configPath);
            s->delayUnits=AddControl(hwnd,L"STATIC",L"Delay: mm",0,590,758,120,22);
            for(int band=0;band<3;++band) {
                const int x=24+236*band;
                s->delaySliders[band]=AddControl(hwnd,TRACKBAR_CLASSW,L"Delay",TBS_NOTICKS,x,702,132,21,ID_DELAY_BASE+band);
                s->delayValues[band]=AddControl(hwnd,L"STATIC",L"",0,x+137,703,72,20);
                SendMessageW(s->delaySliders[band],TBM_SETRANGE,TRUE,MAKELPARAM(-50,0));
                SendMessageW(s->delaySliders[band],TBM_SETPAGESIZE,0,5);
                SendMessageW(s->delaySliders[band],TBM_SETPOS,TRUE,-static_cast<int>(std::round(s->settings.delayMs[band].load()*343.0)));
            }
            UpdateDelayLabels(*s);

            s->subButton=AddControl(hwnd,L"BUTTON",L"Subsonic OFF",BS_PUSHBUTTON,610,521,110,24,ID_SUBSONIC);
            s->subSlider=AddControl(hwnd,TRACKBAR_CLASSW,L"Subsonic frequency",TBS_NOTICKS,725,521,95,24,ID_SUB_FREQ);
            SendMessageW(s->subSlider,TBM_SETRANGE,TRUE,MAKELPARAM(10,50));
            SendMessageW(s->subSlider,TBM_SETPOS,TRUE,static_cast<int>(s->settings.protection.cutoff.load()));
            s->subLabel=AddControl(hwnd,L"STATIC",L"",0,825,524,60,21);
            s->limitButton=AddControl(hwnd,L"BUTTON",L"Limiter OFF",BS_PUSHBUTTON,900,521,105,24,ID_LIMITER);
            s->limitSlider=AddControl(hwnd,TRACKBAR_CLASSW,L"Limiter ceiling",TBS_NOTICKS,1010,521,70,24,ID_LIMIT_LEVEL);
            SendMessageW(s->limitSlider,TBM_SETRANGE,TRUE,MAKELPARAM(0,120));
            SendMessageW(s->limitSlider,TBM_SETPOS,TRUE,static_cast<int>(s->settings.protection.ceilingDb.load()*10)+120);
            s->limitLabel=AddControl(hwnd,L"STATIC",L"",0,1085,524,79,21);
            UpdateProtectionUi(*s);
            AddControl(hwnd,L"STATIC",L"Tone: ",0,350,524,45,21);
            s->tiltSlider=AddControl(hwnd,TRACKBAR_CLASSW,L"Tilt",TBS_NOTICKS,400,521,125,24,ID_TILT);
            SetPropW(s->tiltSlider,L"StudioGradientRail",reinterpret_cast<HANDLE>(1));
            SendMessageW(s->tiltSlider,TBM_SETRANGE,TRUE,MAKELPARAM(0,60));
            SendMessageW(s->tiltSlider,TBM_SETPOS,TRUE,static_cast<int>(std::round(s->settings.tiltDb.load()*10))+30);
            s->tiltLabel=AddControl(hwnd,L"STATIC",L"",0,530,524,65,21);
            wchar_t tiltText[32]{};swprintf_s(tiltText,L"%+.1f dB",s->settings.tiltDb.load());SetWindowTextW(s->tiltLabel,tiltText);
            s->startupButton=AddControl(hwnd,L"BUTTON",WindowsStartup::Enabled()?L"Startup: ON":L"Startup: OFF",BS_PUSHBUTTON,1024,713,140,24,ID_WINDOWS_STARTUP);
            AddControl(hwnd,L"BUTTON",L"Load FIR WAV",BS_PUSHBUTTON,20,788,140,26,ID_FIR_LOAD);
            AddControl(hwnd,L"BUTTON",L"Measure WAV > FIR",BS_PUSHBUTTON,170,788,180,26,ID_FIR_MEASURE);
            AddControl(hwnd,L"BUTTON",L"Clear FIR",BS_PUSHBUTTON,360,788,100,26,ID_FIR_CLEAR);
            s->firToggle=AddControl(hwnd,L"BUTTON",L"FIR OFF",BS_PUSHBUTTON,470,788,100,26,ID_FIR_TOGGLE);
            s->firStatus=AddControl(hwnd,L"STATIC",L"No FIR loaded",SS_PATHELLIPSIS,20,818,692,22);
            UpdateFirUi(*s);
            s->loudnessButton=AddControl(hwnd,L"BUTTON",L"Loudness OFF",BS_PUSHBUTTON,250,37,120,21,ID_LOUDNESS);
            s->loudnessStrength=AddControl(hwnd,TRACKBAR_CLASSW,L"Loudness strength",TBS_NOTICKS,380,37,130,21,ID_LOUDNESS_STRENGTH);
            SendMessageW(s->loudnessStrength,TBM_SETRANGE,TRUE,MAKELPARAM(0,100));
            SendMessageW(s->loudnessStrength,TBM_SETPOS,TRUE,static_cast<int>(s->settings.loudness.strength.load()*100));
            s->loudnessReference=AddControl(hwnd,L"BUTTON",L"Set reference",BS_PUSHBUTTON,520,37,155,21,ID_LOUDNESS_REFERENCE);
            s->loudnessStatus=AddControl(hwnd,L"STATIC",L"",0,690,38,450,21);

            I18n::Refresh(hwnd);
            s->languageCombo=AddControl(hwnd,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_VSCROLL,20,38,180,260,ID_LANGUAGE);
            HWND themeButton=AddControl(hwnd,L"BUTTON",L"Day / Night",BS_OWNERDRAW,208,37,30,24,ID_THEME);
            SetPropW(themeButton,L"StudioThemeToggle",reinterpret_cast<HANDLE>(1));
            Studio::Hint(themeButton,L"День / ночь: переключить тему интерфейса.",L"Day / night: switch the interface theme.");
            for(const auto& language:I18n::Languages)
                SendMessageW(s->languageCombo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(language.name));
            SendMessageW(s->languageCombo,CB_SETCURSEL,I18n::Current(),0);
            int selectedRate = 0;
            for(int i=0;i<7;++i) {
                SendMessageW(s->rateCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(labels[i]));
                if(rates[i]==s->settings.sampleRate.load()) selectedRate=i;
            }
            SendMessageW(s->rateCombo, CB_SETCURSEL, selectedRate, 0);
            s->inputFormat = AddControl(hwnd, L"STATIC", L"Reading input...", 0, 750, 690, 264, 22);
            s->outputFormat = AddControl(hwnd, L"STATIC", L"Reading output...", 0, 750, 716, 414, 22);
            s->formatStatus = AddControl(hwnd, L"STATIC", L"", 0, 750, 746, 414, 40);
            AddControl(hwnd, L"BUTTON", L"Refresh formats", BS_PUSHBUTTON, 1024, 680, 140, 26, ID_FORMAT_REFRESH);
            HWND signature=AddControl(hwnd,L"STATIC",L"Aureon Virtual Xover",SS_OWNERDRAW,750,785,414,34);
            SetPropW(signature,L"StudioSignature",reinterpret_cast<HANDLE>(1));
            s->versionLabel=AddControl(hwnd,L"STATIC",AUREON_VERSION,SS_RIGHT|SS_CENTERIMAGE,1044,831,120,20);
            SetWindowLongPtrW(s->versionLabel,GWL_STYLE,GetWindowLongPtrW(s->versionLabel,GWL_STYLE)&~WS_TABSTOP);
            RefreshDevices(*s);
            s->equalizerPanel = CreateEqualizerPanel(hwnd, s->settings, s->configPath);
            if (!s->equalizerPanel) return -1;
            const auto hint=[&](int id,const wchar_t* ru,const wchar_t* en){Studio::Hint(GetDlgItem(hwnd,id),ru,en);};
            hint(ID_START_BUTTON,L"Запустить обработку звука на выбранных устройствах.",L"Start audio processing on the selected devices.");
            hint(ID_STOP_BUTTON,L"Остановить обработку звука, оставив программу открытой.",L"Stop audio processing and keep the app open.");
            hint(ID_HOLD_EXIT,L"Удерживайте 2 секунды для полного выхода. Отпустите раньше, чтобы отменить.",L"Hold for 2 seconds to exit. Release early to cancel.");
            hint(ID_LANGUAGE,L"Язык интерфейса.",L"Interface language.");
            hint(ID_INPUT,L"Устройство, с которого программа получает стереосигнал.",L"Device supplying the stereo input signal.");
            hint(ID_OUTPUT,L"Устройство воспроизведения для выходов кроссовера.",L"Playback device for the crossover outputs.");
            hint(ID_RATE,L"Частота DSP равна частоте выхода Windows. Вход с меньшей частотой автоматически повышается до выходной. Ручной выбор должен совпадать с выходом.",L"DSP uses the Windows output rate. Lower-rate input is automatically upsampled. A manual rate must match the output.");
            hint(ID_REFRESH,L"Повторно найти подключённые аудиоустройства.",L"Scan for connected audio devices again.");
            hint(ID_FORMAT_REFRESH,L"Обновить сведения о форматах входа и выхода.",L"Refresh input and output format diagnostics.");
            hint(ID_WINDOWS_STARTUP,L"Запускать программу автоматически при входе в Windows.",L"Launch the app automatically when signing in to Windows.");
            hint(ID_BANDS,L"Режим кроссовера. В 2,5 полосы MID не режется снизу. Меняется при остановленном DSP.",L"Crossover mode. In 2.5-way mode MID has no high-pass. Stop DSP to change modes.");
            hint(ID_SLOPE,L"Крутизна фильтров: 12–48 дБ/окт. Больше — резче разделение полос.",L"HIGH crossover slope: 12–48 dB/oct. Higher values separate bands more sharply.");
            hint(ID_FREQ,L"Верхняя частота раздела: LOW/HIGH для двух полос, MID/HIGH для трёх и 2,5.",L"Upper crossover: LOW/HIGH in 2-way, MID/HIGH in 3-way and 2.5-way.");
            hint(ID_LOW_SLOPE,L"Крутизна LOW/MID: 12–48 дБ/окт. В 2,5 полосы меняет только спад LOW.",L"LOW/MID slope: 12–48 dB/oct. In 2.5-way mode only the LOW roll-off changes.");
            hint(ID_LOW_FREQ,L"Нижняя частота раздела. В 2,5 полосы ограничивает сверху только LOW.",L"Lower crossover frequency. In 2.5-way mode it only limits LOW from above.");
            for(int id:{ID_LOW,ID_MID,ID_HIGH})hint(id,L"Уровень этой полосы: от −12 до 0 дБ.",L"This band's output level: -12 to 0 dB.");
            for(int id:{ID_LOW_MUTE,ID_MID_MUTE,ID_HIGH_MUTE})hint(id,L"Отключить звук только этой полосы.",L"Mute only this band.");
            for(int id:{ID_LOW_ROUTE,ID_MID_ROUTE,ID_HIGH_ROUTE})hint(id,L"Пара выходных каналов для этой полосы. Меняется при остановленном DSP.",L"Output channel pair for this band. Stop DSP to change routing.");
            for(int band=0;band<3;++band)hint(ID_DELAY_BASE+band,L"Выравнивание полос по времени в миллиметрах. Отрицательное значение добавляет задержку.",L"Time alignment in millimetres. A negative value adds delay.");
            hint(ID_LOUDNESS,L"Компенсация баса и ВЧ на тихой громкости. Работает ниже опорного уровня.",L"Bass and treble compensation at low volume. Active below the reference level.");
            hint(ID_LOUDNESS_STRENGTH,L"Сила Loudness. Ноль — без коррекции; эффект растёт при снижении громкости ниже опорной.",L"Loudness strength. Zero disables correction; the effect grows below the reference volume.");
            hint(ID_LOUDNESS_REFERENCE,L"Запомнить текущую громкость Windows как уровень, выше которого коррекция Loudness не нужна.",L"Use the current Windows volume as the reference above which Loudness correction is unnecessary.");
            hint(ID_SUBSONIC,L"Убрать самые низкие частоты перед кроссовером. Действует на все полосы.",L"Remove very low frequencies before the crossover. Affects all bands.");
            hint(ID_SUB_FREQ,L"Частота среза сабсоника: 10–50 Гц.",L"Subsonic cutoff frequency: 10–50 Hz.");
            hint(ID_LIMITER,L"Ограничивать пики выходного сигнала заданным уровнем.",L"Limit output signal peaks to the selected ceiling.");
            hint(ID_LIMIT_LEVEL,L"Максимальный выходной уровень лимитера в дБ.",L"Limiter output ceiling in dB.");
            hint(ID_TILT,L"Наклон АЧХ с плавным ограничением по краям. 0 дБ на 1 кГц. Значение ползунка задаёт примерный предел подъёма и спада; при ±3 дБ на 100 Гц и 10 кГц получается около ∓2,75 и ±2,75 дБ. Минус — теплее, плюс — ярче.",L"Frequency tilt with smooth edge limiting. 0 dB at 1 kHz. The slider sets the approximate boost/cut limit; +3 dB gives about -2.75 dB at 100 Hz and +2.75 dB at 10 kHz. Negative is warmer, positive is brighter.");
            hint(ID_FIR_LOAD,L"Загрузить готовый корректирующий импульс WAV. Моно — для обоих каналов, стерео — отдельно L/R. Частота файла должна совпадать с DSP. Загрузка доступна при остановленном DSP.",L"Load a ready-made correction impulse WAV. Mono applies to both channels; stereo processes L/R separately. The file rate must match DSP. Stop DSP before loading.");
            hint(ID_FIR_MEASURE,L"Рассчитать FIR под ровную АЧХ из измеренного импульсного отклика WAV. Нужен импульс, а не запись свипа или музыки. Частота файла должна совпадать с DSP. Загрузка доступна при остановленном DSP.",L"Calculate a flat-response FIR from a measured impulse response WAV. Use an impulse, not a sweep or music recording. The file rate must match DSP. Stop DSP before loading.");
            hint(ID_FIR_CLEAR,L"Убрать загруженный FIR и забыть сохранённый путь. Сам WAV не удаляется. Доступно при остановленном DSP.",L"Remove the loaded FIR and its saved path. The WAV file is not deleted. Stop DSP before clearing.");
            hint(ID_FIR_TOGGLE,L"Включить или обойти загруженный FIR на лету с плавным переходом 30 мс. В обходе задержка и нагрузка CPU сохраняются. Состояние запоминается после перезапуска.",L"Enable or bypass the loaded FIR live with a smooth 30 ms transition. Bypass retains latency and CPU load. The state is restored after restart.");
            s->placements.push_back({s->equalizerPanel,16,58,1148,430});

            SendMessageW(
                s->freqSlider,
                TBM_SETRANGE, TRUE,
                MAKELPARAM(500, 8000)
            );

            SendMessageW(
                s->lowSlider,
                TBM_SETRANGE, TRUE,
                MAKELPARAM(-12, 0)
            );

            SendMessageW(
                s->highSlider,
                TBM_SETRANGE, TRUE,
                MAKELPARAM(-12, 0)
            );

            SendMessageW(
                s->freqSlider,
                TBM_SETPOS, TRUE, static_cast<LPARAM>(s->settings.frequency.load())
            );

            SendMessageW(
                s->lowSlider,
                TBM_SETPOS, TRUE, static_cast<LPARAM>(s->settings.lowGainDb.load())
            );

            SendMessageW(
                s->highSlider,
                TBM_SETPOS, TRUE, static_cast<LPARAM>(s->settings.highGainDb.load())
            );

            SendMessageW(s->lowFreqSlider, TBM_SETRANGE, TRUE, MAKELPARAM(80, 1000));
            SendMessageW(s->lowFreqSlider, TBM_SETPOS, TRUE, static_cast<LPARAM>(s->settings.lowFrequency.load()));
            SendMessageW(s->midSlider, TBM_SETRANGE, TRUE, MAKELPARAM(-12, 0));
            SendMessageW(s->midSlider, TBM_SETPOS, TRUE, static_cast<LPARAM>(s->settings.midGainDb.load()));
            SendMessageW(s->bandCombo, CB_SETCURSEL, s->settings.bands.load()==TwoAndHalfWay?4:s->settings.bands.load()==0?0:HasMidOutput(s->settings.bands.load())?(s->settings.subMono.load()?3:2):1, 0);
            CheckDlgButton(hwnd, ID_MID_MUTE, s->settings.midMute.load() ? BST_CHECKED : BST_UNCHECKED);
            UpdateBandUi(*s);
            CheckDlgButton(hwnd, ID_LOW_MUTE, s->settings.lowMute.load() ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hwnd, ID_HIGH_MUTE, s->settings.highMute.load() ? BST_CHECKED : BST_UNCHECKED);
            UpdateLabels(*s);
            s->initializing = false;
            LayoutStudio(hwnd,*s);
            UpdateFormatPanel(*s);
            s->formatSnapshotValid = true;
            // Autostart only when both previously saved endpoint IDs still exist.
            if (s->allowAutoStart && s->configLoaded && s->settings.autoStart.load() &&
                !s->savedInputId.empty() && !s->savedOutputId.empty() &&
                SelectDeviceId(s->inputCombo, s->inputs, s->savedInputId) &&
                SelectDeviceId(s->outputCombo, s->outputs, s->savedOutputId))
                PostMessageW(hwnd, WM_APP + 1, 0, 0);

            SetTimer(hwnd, 1, 250, nullptr);
            return 0;
        }

        case WM_ENTERSIZEMOVE:
        case WM_EXITSIZEMOVE:
            if (s && s->equalizerPanel)
                SetEqualizerMoveSize(s->equalizerPanel, msg == WM_ENTERSIZEMOVE);
            break;

        case WM_SIZE:
            if(s && !s->initializing && wp==SIZE_MINIMIZED) HideToTray(hwnd,*s);
            if(s && !s->initializing && wp != SIZE_MINIMIZED) LayoutStudio(hwnd,*s);
            return 0;
        case WM_CLOSE:
            if(s) {
                SaveSettings(*s);
                if(HideToTray(hwnd,*s)) return 0;
            }
            DestroyWindow(hwnd);return 0;
        case WM_QUERYENDSESSION:
            if(s) SaveSettings(*s);
            return TRUE;
        case WM_ENDSESSION:
            if(wp) DestroyWindow(hwnd);
            return 0;
        case WM_TRAY:
            if(s) {
                const UINT event=LOWORD(lp);
                if(event==WM_LBUTTONDBLCLK || event==NIN_SELECT || event==NIN_KEYSELECT) {
                    RestoreWindow(hwnd);
                } else if(event==WM_CONTEXTMENU || event==WM_RBUTTONUP) {
                    HMENU menu=CreatePopupMenu();
                    if(!menu) return 0;
                    AppendMenuW(menu,MF_STRING,ID_TRAY_OPEN,I18n::Text(L"Open Aureon Virtual Xover").c_str());
                    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
                    AppendMenuW(menu,MF_STRING,ID_EXIT,I18n::Text(L"Exit").c_str());
                    SetMenuDefaultItem(menu,ID_TRAY_OPEN,FALSE);
                    POINT point{};GetCursorPos(&point);
                    SetForegroundWindow(hwnd);
                    const UINT command=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,
                        point.x,point.y,0,hwnd,nullptr);
                    DestroyMenu(menu);
                    PostMessageW(hwnd,WM_NULL,0,0);
                    if(command) PostMessageW(hwnd,WM_COMMAND,command,0);
                }
            }
            return 0;
        case WM_GETMINMAXINFO: {
            auto* limits=reinterpret_cast<MINMAXINFO*>(lp);
            limits->ptMinTrackSize={960,680};return 0;
        }

        case WM_APP + 1:
            if (s) StartAudio(hwnd, *s);
            return 0;

        case WM_HSCROLL:
            if(s)for(int band=0;band<3;++band)if(reinterpret_cast<HWND>(lp)==s->delaySliders[band]) {
                s->settings.delayMs[band]=-static_cast<double>(SendMessageW(s->delaySliders[band],TBM_GETPOS,0,0))/343;
                UpdateDelayLabels(*s);SaveSettings(*s);return 0;
            }
            if(s && reinterpret_cast<HWND>(lp)==s->tiltSlider) {
                s->settings.tiltDb=(static_cast<int>(SendMessageW(s->tiltSlider,TBM_GETPOS,0,0))-30)/10.0;
                wchar_t text[32]{};swprintf_s(text,L"%+.1f dB",s->settings.tiltDb.load());SetWindowTextW(s->tiltLabel,text);
                SaveSettings(*s);InvalidateRect(s->equalizerPanel,nullptr,FALSE);return 0;
            }
            if(s && (reinterpret_cast<HWND>(lp)==s->subSlider || reinterpret_cast<HWND>(lp)==s->limitSlider)) {
                const HWND slider=reinterpret_cast<HWND>(lp);
                const int value=static_cast<int>(SendMessageW(slider,TBM_GETPOS,0,0));
                if(slider==s->subSlider)s->settings.protection.cutoff=static_cast<double>(value);
                else s->settings.protection.ceilingDb=(value-120)/10.0;
                UpdateProtectionUi(*s);SaveSettings(*s);return 0;
            }
            if(s && reinterpret_cast<HWND>(lp)==s->loudnessStrength) {
                s->settings.loudness.strength=static_cast<double>(SendMessageW(s->loudnessStrength,TBM_GETPOS,0,0))/100;
                UpdateLoudnessVolume(*s);SaveSettings(*s);return 0;
            }
            if(s && (reinterpret_cast<HWND>(lp)==s->slopeSlider || reinterpret_cast<HWND>(lp)==s->lowSlopeSlider)) {
                const bool low=reinterpret_cast<HWND>(lp)==s->lowSlopeSlider;
                const int slope=12*static_cast<int>(SendMessageW(low?s->lowSlopeSlider:s->slopeSlider,TBM_GETPOS,0,0));
                (low?s->settings.lowCrossoverSlope:s->settings.crossoverSlope).store(slope);
                SetWindowTextW(low?s->lowSlopeValue:s->slopeValue,(L"LR "+std::to_wstring(slope)+L" dB/oct").c_str());
                SaveSettings(*s);InvalidateRect(s->equalizerPanel,nullptr,FALSE);return 0;
            }
            if (s)
                UpdateLabels(*s);
            return 0;

        case WM_COMMAND:
            if (s)
            {
                switch (LOWORD(wp))
                {
                case ID_FIR_TOGGLE:
                    if(s->settings.firProfile) {
                        s->settings.firEnabled=!s->settings.firEnabled.load();UpdateFirUi(*s);SaveSettings(*s);
                    }
                    return 0;
                case ID_FIR_LOAD:
                case ID_FIR_MEASURE: {
                    if(s->starting || s->settings.running.load())return 0;
                    const bool measurement=LOWORD(wp)==ID_FIR_MEASURE;
                    wchar_t path[32768]{};
                    OPENFILENAMEW dialog{};dialog.lStructSize=sizeof(dialog);dialog.hwndOwner=hwnd;
                    dialog.lpstrFilter=L"WAV impulse (*.wav)\0*.wav\0\0";
                    dialog.lpstrFile=path;dialog.nMaxFile=32768;
                    dialog.lpstrTitle=measurement?L"Measurement impulse WAV - calculate flat correction":L"Ready-made correction FIR WAV";
                    dialog.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
                    if(!GetOpenFileNameW(&dialog))return 0;
                    try {
                        auto profile=Fir::LoadWav(path,measurement?Fir::Mode::Measurement:Fir::Mode::Correction);
                        // Join any completed audio thread before changing its immutable settings.
                        StopAudio(*s);
                        s->settings.firProfile=std::move(profile);
                        s->settings.firEnabled=true;
                        s->firPath=path;s->firMode=measurement?Fir::Mode::Measurement:Fir::Mode::Correction;
                        s->firLoadError.clear();
                        UpdateFirUi(*s);SaveSettings(*s);
                    } catch(const std::exception& error) {
                        const std::string message=error.what();
                        const std::wstring wide(message.begin(),message.end());
                        MessageBoxW(hwnd,wide.c_str(),L"FIR WAV",MB_OK|MB_ICONERROR);
                    }
                    return 0;
                }
                case ID_FIR_CLEAR:
                    if(s->starting || s->settings.running.load())return 0;
                    StopAudio(*s);s->settings.firProfile.reset();s->firPath.clear();s->firLoadError.clear();
                    UpdateFirUi(*s);SaveSettings(*s);return 0;
                case ID_TRAY_OPEN:
                    RestoreWindow(hwnd);return 0;
                case ID_WINDOWS_STARTUP: {
                    const auto error=WindowsStartup::SetEnabled(!WindowsStartup::Enabled());
                    if(error!=ERROR_SUCCESS) {
                        wchar_t message[512]{};
                        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,
                            static_cast<DWORD>(error),0,message,512,nullptr);
                        MessageBoxW(hwnd,message,L"Aureon Virtual Xover",MB_OK|MB_ICONERROR);
                    }
                    SetWindowTextW(s->startupButton,WindowsStartup::Enabled()?L"Startup: ON":L"Startup: OFF");
                    return 0;
                }
                case ID_SUBSONIC:
                    s->settings.protection.subsonic=!s->settings.protection.subsonic.load();
                    UpdateProtectionUi(*s);SaveSettings(*s);return 0;
                case ID_LIMITER:
                    s->settings.protection.limiter=!s->settings.protection.limiter.load();
                    UpdateProtectionUi(*s);SaveSettings(*s);return 0;
                case ID_LOUDNESS:
                    s->settings.loudness.enabled=!s->settings.loudness.enabled.load();
                    UpdateLoudnessVolume(*s);SaveSettings(*s);return 0;
                case ID_LOUDNESS_REFERENCE:
                    UpdateLoudnessVolume(*s);
                    if(s->settings.loudness.available.load())s->settings.loudness.referenceDb=s->settings.loudness.volumeDb.load();
                    UpdateLoudnessVolume(*s);SaveSettings(*s);return 0;
                case ID_THEME:
                    Studio::SetDayMode(!Studio::DayMode);
                    SaveSettings(*s);
                    RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);
                    return 0;
                case ID_LANGUAGE:
                    if(HIWORD(wp)==CBN_SELCHANGE) {
                        const int selected=static_cast<int>(SendMessageW(s->languageCombo,CB_GETCURSEL,0,0));
                        if(selected>=0 && selected<12) {
                            I18n::Select(I18n::Languages[selected].code);
                            WritePrivateProfileStringW(L"UI",L"Language",I18n::Languages[selected].code,s->configPath.c_str());
                            I18n::Refresh(hwnd);
                            const auto tray=TrayData(*s);auto updated=tray;
                            Shell_NotifyIconW(NIM_MODIFY,&updated);
                        }
                    }
                    return 0;
                case ID_BANDS:
                    if (HIWORD(wp)==CBN_SELCHANGE && !s->settings.running.load() && !s->starting) {
                        const auto selected=SendMessageW(s->bandCombo,CB_GETCURSEL,0,0);
                        s->settings.bands.store(selected==4?TwoAndHalfWay:selected==0?0:selected>=2?3:2);
                        s->settings.subMono.store(selected==3);
                        UpdateBandUi(*s); SaveSettings(*s); UpdateFormatPanel(*s);
                    }
                    return 0;
                case ID_HIGH_ROUTE:
                case ID_MID_ROUTE:
                case ID_LOW_ROUTE:
                    if (HIWORD(wp)==CBN_SELCHANGE && !s->updatingRoutes &&
                        !s->settings.running.load() && !s->starting) {
                        const int band=LOWORD(wp)==ID_HIGH_ROUTE ? 0 : LOWORD(wp)==ID_MID_ROUTE ? 1 : 2;
                        HWND combo=s->routeCombo[band];
                        int row=static_cast<int>(SendMessageW(combo,CB_GETCURSEL,0,0));
                        if (row>=0) {
                            const int route=static_cast<int>(SendMessageW(combo,CB_GETITEMDATA,row,0));
                            std::atomic<int>* assignments[]={&s->settings.highRoute,&s->settings.midRoute,&s->settings.lowRoute};
                            const int previous=assignments[band]->load();
                            if(route>=0)for(int other=0;other<3;++other)
                                if(other!=band && (other!=1 || HasMidOutput(s->settings.bands.load())) && assignments[other]->load()==route)
                                    assignments[other]->store(previous);
                            if (band==0) s->settings.highRoute.store(route);
                            if (band==1) s->settings.midRoute.store(route);
                            if (band==2) s->settings.lowRoute.store(route);
                            RefreshRoutes(*s); SaveSettings(*s);
                        }
                    }
                    return 0;
                case ID_MID_MUTE:
                    s->settings.midMute.store(SendMessageW(reinterpret_cast<HWND>(lp),BM_GETCHECK,0,0)==BST_CHECKED);
                    SaveSettings(*s); return 0;
                case ID_RATE:
                    if (HIWORD(wp) == CBN_SELCHANGE && !s->settings.running.load() && !s->starting) {
                        const unsigned rates[] = {0, 44100, 48000, 88200, 96000, 176400, 192000};
                        int index = static_cast<int>(SendMessageW(s->rateCombo, CB_GETCURSEL, 0, 0));
                        if (index >= 0 && index < 7) s->settings.sampleRate.store(rates[index]);
                        SaveSettings(*s);
                        UpdateFormatPanel(*s);
                    }
                    return 0;
                case ID_INPUT:
                case ID_OUTPUT:
                    if (HIWORD(wp) == CBN_SELCHANGE) {
                        int in = static_cast<int>(SendMessageW(s->inputCombo, CB_GETCURSEL, 0, 0));
                        int out = static_cast<int>(SendMessageW(s->outputCombo, CB_GETCURSEL, 0, 0));
                        if (in >= 0 && static_cast<size_t>(in) < s->inputs.size()) s->savedInputId = s->inputs[in].id;
                        if (out >= 0 && static_cast<size_t>(out) < s->outputs.size()) s->savedOutputId = s->outputs[out].id;
                        SaveSettings(*s);
                        UpdateFormatPanel(*s);
                    }
                    return 0;
                case ID_START_BUTTON:
                    StartAudio(hwnd, *s);
                    return 0;
                case ID_STOP_BUTTON:
                    StopAudio(*s);
                    return 0;
                case ID_REFRESH:
                    RefreshDevices(*s);
                    return 0;
                case ID_FORMAT_REFRESH: {
                    const unsigned oldIn = s->lastInputRate, oldOut = s->lastOutputRate;
                    const unsigned oldChannels = s->lastOutputChannels;
                    const unsigned oldMixIn = s->lastInputMixRate, oldMixOut = s->lastOutputMixRate;
                    UpdateFormatPanel(*s);
                    if (s->wantRunning && s->formatSnapshotValid &&
                        (oldIn != s->lastInputRate || oldOut != s->lastOutputRate ||
                         oldMixIn != s->lastInputMixRate || oldMixOut != s->lastOutputMixRate ||
                         oldChannels != s->lastOutputChannels)) {
                        StopAudio(*s, false);
                        UpdateFormatPanel(*s);
                        if (FormatsReadyForDSP(*s)) StartAudio(hwnd, *s);
                    }
                    s->formatSnapshotValid = true;
                    return 0;
                }
                    case ID_EXIT:
                    DestroyWindow(hwnd);
                    return 0;

                case ID_LOW_MUTE:
                    s->settings.lowMute.store(
                        SendMessageW(
                            reinterpret_cast<HWND>(lp),
                            BM_GETCHECK, 0, 0
                        ) == BST_CHECKED
                    );
                    SaveSettings(*s);
                    break;

                case ID_HIGH_MUTE:
                    s->settings.highMute.store(
                        SendMessageW(
                            reinterpret_cast<HWND>(lp),
                            BM_GETCHECK, 0, 0
                        ) == BST_CHECKED
                    );
                    SaveSettings(*s);
                    break;
                }
            }
            return 0;

        case WM_TIMER:
            if (s)
            {
                UpdateLoudnessVolume(*s);
                const unsigned events = s->endpointEvents.load(std::memory_order_relaxed);
                // 2 seconds polling + immediate follow-up on Windows endpoint notifications.
                const bool poll = (++s->timerTicks % 8 == 0) ||
                                  (events != s->processedEndpointEvents);
                if (poll) {
                    s->processedEndpointEvents = events;
                    const unsigned oldIn = s->lastInputRate;
                    const unsigned oldOut = s->lastOutputRate;
                    const unsigned oldMixIn = s->lastInputMixRate;
                    const unsigned oldMixOut = s->lastOutputMixRate;
                    const unsigned oldChannels = s->lastOutputChannels;
                    UpdateFormatPanel(*s);
                    const bool changed = s->formatSnapshotValid &&
                        (oldIn != s->lastInputRate || oldOut != s->lastOutputRate ||
                         oldMixIn != s->lastInputMixRate || oldMixOut != s->lastOutputMixRate ||
                         oldChannels != s->lastOutputChannels);
                    s->formatSnapshotValid = true;
                    if (changed && s->wantRunning && (s->settings.running.load() || s->starting)) {
                        StopAudio(*s, false);
                        UpdateFormatPanel(*s);
                        SetEngineStatus(*s, EngineStatus::Starting, L"Format changed - checking compatibility...");
                    }
                    if (s->wantRunning && !s->settings.running.load() &&
                        !s->starting && FormatsReadyForDSP(*s)) {
                        StartAudio(hwnd, *s);
                    }
                }
                if (s->failed.load())
                {
                    s->starting = false;
                    s->wantRunning = false;
                    // A failed engine must be explicitly restarted, unless a format
                    // change is detected and compatibility has been restored.
                    EnableWindow(s->inputCombo, TRUE);
                    EnableWindow(s->outputCombo, TRUE);
                    EnableWindow(s->rateCombo, TRUE);
                    EnableWindow(s->bandCombo, TRUE);
                    for (HWND h:s->routeCombo) EnableWindow(h,TRUE);
                    SetEngineStatus(*s, EngineStatus::Error, L"AUDIO ERROR");
                    if (!s->errorShown)
                    {
                        s->errorShown = true;
                        std::string error;
                        { std::lock_guard<std::mutex> lock(s->errorMutex); error = s->error; }
                        if (error.empty()) error = "Unknown audio engine error";
                        MessageBoxA(hwnd, error.c_str(),
                            "Universal Audio DSP - Audio Error", MB_OK | MB_ICONERROR);
                    }
                }
                else if (s->settings.running.load()) {
                    wchar_t status[128];
                    swprintf_s(status, L"AUDIO ENGINE RUNNING - %u Hz / Float32",
                        s->settings.actualSampleRate.load());
                    SetEngineStatus(*s, EngineStatus::Running, status);
                }
                else if (s->starting && s->settings.stopRequested.load())
                    SetEngineStatus(*s, EngineStatus::Stopped, L"DSP stopped");
                else if (s->starting)
                    SetEngineStatus(*s, EngineStatus::Starting, L"Audio engine starting...");
                else if (s->wantRunning)
                    SetEngineStatus(*s, EngineStatus::Starting, L"Waiting for compatible audio formats...");
                else
                    SetEngineStatus(*s, EngineStatus::Stopped, L"DSP stopped - select devices and press Start");
            }
            return 0;

        case WM_ERASEBKGND: {
            RECT client{};GetClientRect(hwnd,&client);
            FillRect(reinterpret_cast<HDC>(wp),&client,Studio::BackgroundBrush());return 1;
        }
        case WM_CTLCOLORSTATIC:
            if (s && reinterpret_cast<HWND>(lp) == s->versionLabel) {
                const auto brush=Studio::Color(wp);
                SetTextColor(reinterpret_cast<HDC>(wp),Studio::Muted);
                return brush;
            }
            if (s && reinterpret_cast<HWND>(lp) == s->status) {
                const HDC dc = reinterpret_cast<HDC>(wp);
                COLORREF color = Studio::ThemeColor(RGB(255,106,119),RGB(175,36,54));
                if (s->engineStatus == EngineStatus::Starting) color = Studio::ThemeColor(RGB(245,199,87),RGB(137,93,0));
                if (s->engineStatus == EngineStatus::Running) color = Studio::ThemeColor(RGB(80,226,164),RGB(0,116,75));
                SetTextColor(dc, color);
                SetBkColor(dc, Studio::Background);
                return reinterpret_cast<LRESULT>(Studio::BackgroundBrush());
            }
            if(s && !HasMidOutput(s->settings.bands.load()) &&
                (reinterpret_cast<HWND>(lp)==s->midValue || reinterpret_cast<HWND>(lp)==s->lowFreqValue || reinterpret_cast<HWND>(lp)==s->lowFreqLabel)) {
                Studio::Color(wp);SetTextColor(reinterpret_cast<HDC>(wp),Studio::Muted);
                return reinterpret_cast<LRESULT>(Studio::BackgroundBrush());
            }
            return Studio::Color(wp);
        case WM_CTLCOLORBTN: return Studio::Color(wp);
        case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: return Studio::Color(wp, true);
        case WM_DRAWITEM: {
            const auto& item=*reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if(GetPropW(item.hwndItem,L"StudioSignature")) Studio::Signature(item);
            else if(GetPropW(item.hwndItem,L"ExitHoldState")) Studio::DrawExitHold(item);
            else Studio::Button(item);
            return TRUE;
        }

        case WM_DESTROY:
            if (s) {SaveSettings(*s);RemoveTrayIcon(*s);}
            KillTimer(hwnd, 1);
            PostQuitMessage(0);
            return 0;
        }

        return DefWindowProcW(
            hwnd, msg, wp, lp
        );
    }
}

void RunWin32Gui(bool allowAutoStart, bool startInTray)
{
    HRESULT guiCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninitGuiCom = SUCCEEDED(guiCom);
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_BAR_CLASSES;

    InitCommonControlsEx(&icc);

    GuiState state;
    state.allowAutoStart = allowAutoStart;

    HINSTANCE instance =
        GetModuleHandleW(nullptr);

    const wchar_t* className =
        L"UniversalAudioDSPClassic";

    WNDCLASSW wc{};
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hIcon = Studio::LogoIcon();
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = Studio::BackgroundBrush();

    if (!RegisterClassW(&wc))
    {
        if (uninitGuiCom) CoUninitialize();
        return;
    }

    RECT work{};SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    HWND hwnd = CreateWindowExW(
        0,
        className,
        L"Aureon Virtual Xover | Studio",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        std::min(1200L,work.right-work.left-32), std::min(889L,work.bottom-work.top-32),
        nullptr,
        nullptr,
        instance,
        &state
    );

    if (!hwnd)
    {
        UnregisterClassW(className, instance);
        if (uninitGuiCom) CoUninitialize();
        return;
    }

    using Microsoft::WRL::ComPtr;
    ComPtr<IMMDeviceEnumerator> notificationEnumerator;
    ComPtr<EndpointNotifications> notifications;
    bool notificationsRegistered = false;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
            CLSCTX_ALL, IID_PPV_ARGS(&notificationEnumerator)))) {
        notifications.Attach(new EndpointNotifications(state.endpointEvents));
        notificationsRegistered = SUCCEEDED(
            notificationEnumerator->RegisterEndpointNotificationCallback(notifications.Get()));
    }



    if(!startInTray || !HideToTray(hwnd,state)) {
        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
    }
    AddTrayIcon(hwnd,state);

    MSG msg{};

    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    StopAudio(state);
    state.endpointVolume.Reset();
    if (notificationsRegistered)
        notificationEnumerator->UnregisterEndpointNotificationCallback(notifications.Get());
    notifications.Reset();
    notificationEnumerator.Reset();

    UnregisterClassW(className, instance);
    if (uninitGuiCom) CoUninitialize();
}
