
#include "AudioBridge.h"
#include "DSPProcessor.h"
#include "DSPSettings.h"
#include "LiveDSP.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <thread>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <wrl/client.h>


#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
    constexpr UINT32 MaxSampleRate = 192000;


    void Check(HRESULT hr, const char* operation)
    {
        if (FAILED(hr))
        {
            std::ostringstream message;
            message << operation << " failed, HRESULT=0x" << std::hex
                    << std::uppercase << std::setw(8) << std::setfill('0')
                    << static_cast<unsigned long>(hr);
            if (hr == E_HANDLE) {
                message << " (E_HANDLE: invalid handle).\n\n"
                    "Windows could not open the audio stream.\n"
                    "Press Stop, refresh devices, then press Start to retry.\n"
                    "If the error persists, close audio applications and restart Windows,\n"
                    "then launch this application from File Explorer.\n"
                    "This failure occurs before audio processing starts.";
            }
            throw std::runtime_error(message.str());
        }
    }

    struct StereoFrame
    {
        double left = 0.0;
        double right = 0.0;
    };

    class StereoRingBuffer
    {
    public:
        explicit StereoRingBuffer(size_t capacity) : data_(capacity), capacity_(capacity) {}
        void Push(double left, double right)
        {
            if (count_ == capacity_)
            {
                read_ = (read_ + 1) % capacity_;
                --count_;
            }

            data_[write_] = {left, right};
            write_ = (write_ + 1) % capacity_;
            ++count_;
        }

        StereoFrame Pop()
        {
            if (count_ == 0)
                return {};

            StereoFrame frame = data_[read_];
            read_ = (read_ + 1) % capacity_;
            --count_;

            return frame;
        }

        size_t Size() const { return count_; }

    private:
        std::vector<StereoFrame> data_;
        size_t capacity_;

        size_t read_ = 0;
        size_t write_ = 0;
        size_t count_ = 0;
    };

    bool IsFloat32(const WAVEFORMATEX* format)
    {
        if (format->wBitsPerSample != 32)
            return false;

        if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
            return true;

        if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
            format->cbSize >= 22)
        {
            const auto* ext =
                reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);

            return IsEqualGUID(
                ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
            );
        }

        return false;
    }

    void ValidateFormat(
        const WAVEFORMATEX* format,
        WORD expectedChannels,
        const char* deviceName)
    {
        if (format->nSamplesPerSec < 44100 ||
            format->nSamplesPerSec > MaxSampleRate ||
            format->nChannels != expectedChannels ||
            !IsFloat32(format))
        {
            throw std::runtime_error(
                std::string(deviceName) +
                ": expected 44.1-192 kHz Float32, " +
                std::to_string(expectedChannels) +
                " channels. Check Windows audio format settings."
            );
        }
    }
}

namespace
{
    struct RunningStateGuard
    {
        DSPSettings& settings;

        ~RunningStateGuard()
        {
            settings.running.store(false);
        }
    };
}

void RunAudioBridge(DSPSettings& settings)
{
    settings.running.store(false);
    settings.actualSampleRate.store(0);
    if (settings.captureDeviceId.empty() || settings.renderDeviceId.empty())
        throw std::runtime_error("Select input and output devices first");

    RunningStateGuard runningGuard{settings};

    ComPtr<IMMDeviceEnumerator> enumerator;

    Check(
        CoCreateInstance(
            __uuidof(MMDeviceEnumerator),
            nullptr,
            CLSCTX_ALL,
            IID_PPV_ARGS(&enumerator)
        ),
        "Create device enumerator"
    );

    ComPtr<IMMDevice> captureDevice;
    ComPtr<IMMDevice> renderDevice;

    // 1. Сначала получаем устройства
    Check(
        enumerator->GetDevice(settings.captureDeviceId.c_str(), &captureDevice),
        "Find CABLE Output"
    );

    Check(
        enumerator->GetDevice(settings.renderDeviceId.c_str(), &renderDevice),
        "Find Realtek"
    );

    // 2. Только теперь проверяем состояние VB-CABLE
    DWORD deviceState = 0;

    Check(
        captureDevice->GetState(&deviceState),
        "Get capture device state"
    );

    if (deviceState != DEVICE_STATE_ACTIVE)
    {
        throw std::runtime_error(
            "Selected capture device is not active"
        );
    }



    ComPtr<IAudioClient> captureClient;
    ComPtr<IAudioClient> renderClient;

    Check(
        captureDevice->Activate(
            __uuidof(IAudioClient),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(captureClient.GetAddressOf())
        ),
        "Activate capture client"
    );

    Check(
        renderDevice->Activate(
            __uuidof(IAudioClient),
            CLSCTX_ALL,
            nullptr,
            reinterpret_cast<void**>(renderClient.GetAddressOf())
        ),
        "Activate render client"
    );

    WAVEFORMATEX* captureFormat = nullptr;
    WAVEFORMATEX* renderFormat = nullptr;

    Check(captureClient->GetMixFormat(&captureFormat),
          "Capture GetMixFormat");

    Check(renderClient->GetMixFormat(&renderFormat),
          "Render GetMixFormat");

    try
    {
        ValidateFormat(captureFormat, 2, "Input device");
        if (settings.bands.load()==0 ? (renderFormat->nChannels<2 || renderFormat->nChannels>8 || renderFormat->nChannels%2!=0) : (renderFormat->nChannels != 4 && renderFormat->nChannels != 8))
            throw std::runtime_error("Output requires 4ch or 8ch Windows mix format");
        ValidateFormat(renderFormat, renderFormat->nChannels, "Output device");
        // Do not guess physical jack mapping when the driver reports an unexpected mask.
        if (settings.bands.load()!=0 && renderFormat->nChannels == 8) {
            if (renderFormat->wFormatTag != WAVE_FORMAT_EXTENSIBLE || renderFormat->cbSize < 22)
                throw std::runtime_error("8ch output requires WAVEFORMATEXTENSIBLE channel mask");
            const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(renderFormat);
            constexpr DWORD expectedMask = 0x63F; // FL FR FC LFE BL BR SL SR
            if (ext->dwChannelMask != expectedMask)
                throw std::runtime_error("Unsupported 7.1 speaker channel mask (expected FL FR FC LFE BL BR SL SR)");
        }
        if (HasMidOutput(settings.bands.load()) && renderFormat->nChannels != 8)
            throw std::runtime_error("3-way crossover requires 7.1 / 8ch output");
        const int routes[] = {settings.lowRoute.load(), settings.midRoute.load(), settings.highRoute.load()};
        for (int b=0; b<3; ++b) {
            if (settings.bands.load()==0 || routes[b]==-1 || (b==1 && !HasMidOutput(settings.bands.load()))) continue;
            if (routes[b]<0 || routes[b]>3 || (renderFormat->nChannels==4 && routes[b]>1))
                throw std::runtime_error("Crossover output route not available on this endpoint");
            for (int j=0;j<b;++j) {
                if (j==1 && !HasMidOutput(settings.bands.load())) continue;
                if (routes[b]==routes[j]) throw std::runtime_error("Two bands use the same output jack");
            }
        }
        if (captureFormat->nSamplesPerSec > renderFormat->nSamplesPerSec)
            throw std::runtime_error("Output sample rate must be at least the input sample rate. Downsampling is not enabled.");
        const UINT32 requested = settings.sampleRate.load();
        if (requested != 0 && requested != renderFormat->nSamplesPerSec)
            throw std::runtime_error("Configured sample rate differs from the output Windows mix format. Set the output to the requested rate or select Auto.");

        // Capture delivers stereo frames at the render rate. WASAPI performs
        // high-quality SRC before PEQ, keeping all DSP/time constants at that rate.
        const bool upsample=captureFormat->nSamplesPerSec < renderFormat->nSamplesPerSec;
        const DWORD captureFlags=upsample?
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM|AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY:0;
        if(upsample) {
            captureFormat->nSamplesPerSec=renderFormat->nSamplesPerSec;
            captureFormat->nAvgBytesPerSec=captureFormat->nSamplesPerSec*captureFormat->nBlockAlign;
        }

        constexpr REFERENCE_TIME BufferDuration = 1000000; // 100 ms

        Check(
            captureClient->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                captureFlags,
                BufferDuration,
                0,
                captureFormat,
                nullptr
            ),
            "Initialize capture"
        );

        Check(
            renderClient->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                0,
                BufferDuration,
                0,
                renderFormat,
                nullptr
            ),
            "Initialize render"
        );
    }
    catch (...)
    {
        CoTaskMemFree(captureFormat);
        CoTaskMemFree(renderFormat);
        throw;
    }

    const UINT32 actualRate = captureFormat->nSamplesPerSec;
    const UINT32 outputChannels = renderFormat->nChannels;
    CoTaskMemFree(captureFormat);
    CoTaskMemFree(renderFormat);
    settings.actualSampleRate.store(actualRate);

    ComPtr<IAudioCaptureClient> capture;
    ComPtr<IAudioRenderClient> render;

    Check(
        captureClient->GetService(IID_PPV_ARGS(&capture)),
        "Get capture service"
    );

    Check(
        renderClient->GetService(IID_PPV_ARGS(&render)),
        "Get render service"
    );

    UINT32 renderBufferFrames = 0;

    Check(
        renderClient->GetBufferSize(&renderBufferFrames),
        "Render GetBufferSize"
    );

    StereoRingBuffer ring(static_cast<size_t>(actualRate));

    LiveDSP dsp(settings, actualRate);

    // Fill the output buffer with silence before starting.
    {
        BYTE* buffer = nullptr;

        Check(
            render->GetBuffer(renderBufferFrames, &buffer),
            "Initial render GetBuffer"
        );

        Check(
            render->ReleaseBuffer(
                renderBufferFrames,
                AUDCLNT_BUFFERFLAGS_SILENT
            ),
            "Initial render ReleaseBuffer"
        );
    }

    // Keep streaming at normal priority if MMCSS is unavailable.
    DWORD taskIndex = 0;
    const std::unique_ptr<void, decltype(&AvRevertMmThreadCharacteristics)> audioTask(
        AvSetMmThreadCharacteristicsW(L"Audio", &taskIndex),
        &AvRevertMmThreadCharacteristics
    );

    Check(captureClient->Start(), "Start capture");

    HRESULT startResult = renderClient->Start();

    if (FAILED(startResult))
    {
        captureClient->Stop();
        Check(startResult, "Start render");
    }



    try
    {
        
        settings.running.store(true);

        while (!settings.stopRequested.load())
        {
            UINT32 packetFrames = 0;

            Check(
                capture->GetNextPacketSize(&packetFrames),
                "GetNextPacketSize"
            );

            while (packetFrames > 0)
            {
                BYTE* input = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;

                Check(
                    capture->GetBuffer(
                        &input, &frames, &flags,
                        nullptr, nullptr
                    ),
                    "Capture GetBuffer"
                );

                if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                {
                    for (UINT32 i = 0; i < frames; ++i)
                        ring.Push(0.0, 0.0);
                }
                else
                {
                    const auto* samples =
                        reinterpret_cast<const float*>(input);

                    for (UINT32 i = 0; i < frames; ++i)
                    {
                        ring.Push(
                            static_cast<double>(samples[i * 2]),
                            static_cast<double>(samples[i * 2 + 1])
                        );
                    }
                }

                Check(
                    capture->ReleaseBuffer(frames),
                    "Capture ReleaseBuffer"
                );

                Check(
                    capture->GetNextPacketSize(&packetFrames),
                    "GetNextPacketSize"
                );
            }

            UINT32 padding = 0;

            HRESULT hr = renderClient->GetCurrentPadding(&padding);

            if (hr == AUDCLNT_E_DEVICE_INVALIDATED)
            {
                std::cerr
                    << "\nERROR: Realtek audio device was invalidated.\n"
                    << "The WASAPI render stream must be reinitialized.\n";

                throw std::runtime_error(
                    "WASAPI output device invalidated"
                );
            }

            Check(hr, "GetCurrentPadding");

            UINT32 available = renderBufferFrames - padding;

            if (available > 0)
            {
                BYTE* output = nullptr;

                Check(
                    render->GetBuffer(available, &output),
                    "Render GetBuffer"
                );

                auto* samples = reinterpret_cast<float*>(output);

                for (UINT32 i = 0; i < available; ++i)
                {
                    StereoFrame frame = ring.Pop();

                    const auto processed = dsp.Process(
                        frame.left,
                        frame.right
                    );

                    // Windows speaker channel order: 4ch FL FR BL BR;
                    // 8ch FL FR FC LFE BL BR SL SR.
                    // Center/LFE is not a conventional stereo pair.
                    for (UINT32 ch=0; ch<outputChannels; ++ch)
                        samples[i * outputChannels + ch] = 0.0f;
                    const int routes[3] = {
                        settings.lowRoute.load(), settings.midRoute.load(), settings.highRoute.load()
                    };
                    const int bands = settings.bands.load();
                    if(bands==0) {
                        for(UINT32 ch=0;ch<outputChannels;++ch)samples[i*outputChannels+ch]=static_cast<float>(processed[ch%2]);
                    }
                    for (int band=0; bands!=0 && band<3; ++band) {
                        if (band==1 && !HasMidOutput(bands)) continue;
                        const int route = routes[band];
                        if(route<0)continue;
                        const int base = outputChannels==4 ? (route==0 ? 0 : 2) :
                            (route==0 ? 0 : route==1 ? 4 : route==2 ? 6 : 2);
                        samples[i*outputChannels+base] = static_cast<float>(processed[band*2]);
                        samples[i*outputChannels+base+1] = static_cast<float>(processed[band*2+1]);
                    }
                }

                Check(
                    render->ReleaseBuffer(available, 0),
                    "Render ReleaseBuffer"
                );
            }

            settings.bufferedFrames.store(static_cast<unsigned>(ring.Size()), std::memory_order_relaxed);
            Sleep(5);
        }
    }
    catch (...)
    {
        renderClient->Stop();
        captureClient->Stop();
        throw;
    }

    Check(renderClient->Stop(), "Stop render");
    Check(captureClient->Stop(), "Stop capture");

    std::cout << "\nAudio bridge stopped.\n";
}

void RunAudioBridge()
{
    DSPSettings settings;

    std::thread escapeWatcher([&settings]()
    {
        auto lastReport = std::chrono::steady_clock::now();
        while (!settings.stopRequested.load())
        {
            if (settings.running.load() && std::chrono::steady_clock::now() - lastReport >= std::chrono::seconds(1)) {
                std::cout << "\rBuffered: " << settings.bufferedFrames.load(std::memory_order_relaxed)
                          << " frames     " << std::flush;
                lastReport = std::chrono::steady_clock::now();
            }
            if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
            {
                settings.stopRequested.store(true);
                break;
            }

            Sleep(20);
        }
    });

    try
    {
        RunAudioBridge(settings);
    }
    catch (...)
    {
        settings.stopRequested.store(true);
        escapeWatcher.join();
        throw;
    }

    settings.stopRequested.store(true);
    escapeWatcher.join();
}
