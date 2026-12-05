// Manual hardware diagnostic: initializes the selected capture endpoint only.
// Never starts a stream, reads samples, or changes endpoint settings.
#define NOMINMAX
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <wrl/client.h>
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <thread>
using Microsoft::WRL::ComPtr;
bool Report(const char* stage, HRESULT hr) {
    std::cout << stage << ": 0x" << std::hex << std::setw(8) << std::setfill('0')
              << static_cast<unsigned long>(hr) << std::dec << std::endl;
    return SUCCEEDED(hr);
}
void Probe(const wchar_t* id, DWORD apartment, bool testUpsampling=false) {
    const HRESULT com = CoInitializeEx(nullptr, apartment);
    if (!Report(apartment == COINIT_MULTITHREADED ? "COM MTA" : "COM STA", com)) return;
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        if (Report("Enumerator", CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                CLSCTX_ALL, IID_PPV_ARGS(&enumerator)))) {
            for (int variant = 0; variant < (testUpsampling?5:3); ++variant) {
                const REFERENCE_TIME duration = variant == 1 ? 0 : 1000000;
                std::cout << "Buffer duration: " << duration << std::endl;
                ComPtr<IMMDevice> device;
                if (!Report("GetDevice", enumerator->GetDevice(id, &device))) continue;
                ComPtr<IAudioClient> client;
                if (!Report("Activate", device->Activate(__uuidof(IAudioClient), CLSCTX_ALL,
                        nullptr, reinterpret_cast<void**>(client.GetAddressOf())))) continue;
                WAVEFORMATEX* format = nullptr;
                if (!Report("GetMixFormat", client->GetMixFormat(&format))) continue;
                std::cout << "Format: " << format->nSamplesPerSec << " Hz / "
                          << format->nChannels << " ch / " << format->wBitsPerSample << " bit" << std::endl;
                if(variant>=3) {
                    const DWORD targetRate=variant==3?96000:192000;
                    if(format->nSamplesPerSec>=targetRate){CoTaskMemFree(format);continue;}
                    format->nSamplesPerSec=targetRate;
                    format->nAvgBytesPerSec=targetRate*format->nBlockAlign;
                    std::cout << "Upsampling to: " << targetRate << " Hz" << std::endl;
                }
                const DWORD flags = variant>=3?
                    AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY:
                    variant == 2 ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0;
                std::cout << "Stream flags: " << flags << std::endl;
                const HRESULT initialized = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                    flags, duration, 0, format, nullptr);
                Report("Initialize", initialized);
                if (SUCCEEDED(initialized) && (flags&AUDCLNT_STREAMFLAGS_EVENTCALLBACK)) {
                    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
                    Report("SetEventHandle", client->SetEventHandle(event));
                    client.Reset();
                    if (event) CloseHandle(event);
                }
                CoTaskMemFree(format);
            }
        }
    }
    CoUninitialize();
}
int wmain() {
    BOOL inJob = FALSE;
    IsProcessInJob(GetCurrentProcess(), nullptr, &inJob);
    JOBOBJECT_BASIC_UI_RESTRICTIONS restrictions{};
    QueryInformationJobObject(nullptr, JobObjectBasicUIRestrictions, &restrictions, sizeof(restrictions), nullptr);
    std::cout << "In job: " << inJob << "; UI restrictions: " << restrictions.UIRestrictionsClass << std::endl;
    HANDLE token = nullptr;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        std::cout << "Restricted token: " << IsTokenRestricted(token) << std::endl;
        CloseHandle(token);
    }
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768)) return 1;
    const auto path = std::filesystem::path(local) / L"UniversalAudioDSP" / L"settings.ini";
    wchar_t id[4096]{};
    GetPrivateProfileStringW(L"Audio", L"InputDeviceId", L"", id, 4096, path.c_str());
    if (!id[0]) { std::cerr << "No saved input device\n"; return 1; }
    std::thread([&] { Probe(id, COINIT_MULTITHREADED,true); }).join();
    std::thread([&] { Probe(id, COINIT_APARTMENTTHREADED,true); }).join();
    GetPrivateProfileStringW(L"Audio", L"OutputDeviceId", L"", id, 4096, path.c_str());
    if (id[0]) {
        std::cout << "RENDER endpoint (initialization only, no playback)" << std::endl;
        std::thread([&] { Probe(id, COINIT_MULTITHREADED); }).join();
    }
}
