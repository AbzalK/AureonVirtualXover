   
#include "Win32Gui.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <exception>
#include <string_view>

int WINAPI wWinMain(
    HINSTANCE,
    HINSTANCE,
    PWSTR,
    int
)
{
    bool startInTray=false,allowAutoStart=true;
    int argc=0;
    LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(argv) {
        for(int i=1;i<argc;++i) {
            if(std::wstring_view(argv[i])==L"--tray")startInTray=true;
            if(std::wstring_view(argv[i])==L"--no-autostart")allowAutoStart=false;
        }
        LocalFree(argv);
    }
    // Only one DSP instance per Windows session.
    HANDLE mutex = CreateMutexW(
        nullptr,
        TRUE,
        L"Local\\UniversalAudioDSP_SingleInstance"
    );

    if (!mutex)
    {
        MessageBoxW(
            nullptr,
            L"Cannot create application mutex.",
            L"Universal Audio DSP",
            MB_OK | MB_ICONERROR
        );
        return 1;
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS)
    {
        // Find the existing main window.
        HWND existing = FindWindowW(
            L"UniversalAudioDSPClassic",
            nullptr
        );

        if (existing && !startInTray)
        {
            ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOW);

            SetForegroundWindow(existing);
        }
        else if (!startInTray)
        {
            MessageBoxW(
                nullptr,
                L"Universal Audio DSP is already running.",
                L"Universal Audio DSP",
                MB_OK | MB_ICONINFORMATION
            );
        }

        CloseHandle(mutex);
        return 0;
    }

    HRESULT hr = CoInitializeEx(
        nullptr,
        COINIT_APARTMENTTHREADED
    );

    if (FAILED(hr))
    {
        CloseHandle(mutex);
        return 1;
    }

    try
    {
        RunWin32Gui(allowAutoStart,startInTray);
    }
    catch (const std::exception& e)
    {
        MessageBoxA(
            nullptr,
            e.what(),
            "Universal Audio DSP - Fatal Error",
            MB_OK | MB_ICONERROR
        );
    }

    CoUninitialize();

    CloseHandle(mutex);
    return 0;
}
