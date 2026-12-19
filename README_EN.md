# Aureon Virtual Xover

[Русский](README.md) · **English**

Version **0.4.0** | Windows x64 | [MIT License](LICENSE) | [Release notes in Russian](RELEASE_NOTES.md)

Aureon Virtual Xover is a real-time audio processor for Windows. It applies parametric EQ to a stereo input, splits the signal into frequency bands, and routes each band to separate outputs on a multichannel audio interface. It uses WASAPI shared mode.

Use it to drive an active two-way or three-way speaker system, add a mono subwoofer, or process full-range stereo with the crossover turned off.

## Features

- Double-precision (Float64) processing with Float32 WASAPI input and output. See [Precision and performance](docs/DSP64_RU.md) (in Russian).
- Light and dark themes. Aureon remembers your selection.
- FIR correction from a WAV file or a filter calculated from a measured impulse response.
- Ten parametric EQ bands with Peak, Low Shelf, and High Shelf filters, ±18 dB of gain per band, and a global preamp.
- Interactive frequency response graph, live FFT spectrum, and import and export of AutoEQ / Equalizer APO parametric presets.
- Tilt control to adjust tonal balance around 1 kHz.
- Loudness compensation that follows the Windows volume setting for the selected output device.
- Adjustable 10–50 Hz subsonic filter and a master sample-peak limiter.
- Linkwitz–Riley crossover with 12, 24, 36, or 48 dB/octave slopes. Modes include 2-way, 2.5-way, 3-way, and 2-way + Sub. Set the LOW–MID and MID–HIGH slopes independently.
- Gain, mute, delay, and output routing for each band.
- Automatic saving of settings, system tray controls, optional launch at Windows sign-in, and 12 interface languages.

## Documentation

The following guides are in Russian.

- **[User guide to all controls and settings](docs/USER_GUIDE_RU.md)**
- [Parametric EQ and preset format](README_EQ_RU.md)
- [Loudness compensation](LOUDNESS_RU.md)
- [Subsonic filter and limiter](PROTECTION_RU.md)
- [FIR correction](docs/FIR_RU.md)

The [GitHub publishing guide](docs/PUBLISHING_RU.md) is in English.

## Routing audio from Windows or a media player

**To process audio from a media player, browser, or all of Windows, install [VB-CABLE by VB-Audio](https://vb-audio.com/Cable/) or another virtual audio cable separately.** If you use a physical input on your audio interface, skip to [Quick start](#quick-start).

1. Download VB-CABLE for Windows from the official website, extract the archive, run the installer as administrator, and restart Windows.
2. Select **CABLE Input (VB-Audio Virtual Cable)** as the playback device in your player. To route all system audio through Aureon, set it as the default Windows output device.
3. In Aureon, set **Input** to **CABLE Output (VB-Audio Virtual Cable)**. Set **Output** to your physical audio interface or speakers.
4. In Windows, choose a sample rate supported by both devices and set it on each one. In Aureon, select **Rate → Auto**. Check the routing, turn the volume down, and click **Start DSP**.

**Player / Windows → CABLE Input → VB-CABLE → CABLE Output → Aureon → audio interface → amplifier / speakers**

The device names describe the two ends of the cable. Your player sends audio into **CABLE Input**. Aureon receives it from **CABLE Output**. Keep Aureon’s output connected to your physical device to avoid feeding audio back into the cable.

VB-CABLE is a separate product from VB-Audio. Its own license terms apply. Aureon’s MIT license does not cover it.

## Quick start

1. Run `AureonVirtualXover.exe`. If audio processing starts automatically, click **Stop** before configuring devices.
2. Under **Input**, select a stereo capture device. Under **Output**, select your physical audio interface.
3. Set the same sample rate for both devices in Windows. In Aureon, select **Rate → Auto (Windows mix)**.
4. Choose a crossover mode and assign the output channels for each band. A two-way crossover requires a 4- or 8-channel output. Three-way and 2-way + Sub require an 8-channel Windows output. For a conventional stereo output, select **OFF — full range**.
5. Check the connections and routing, turn the volume down, and click **Start DSP**.

**If you drive individual speaker drivers directly, check the output assignments and crossover frequencies before starting playback.** In **OFF — full range** mode, every output channel receives a full-range signal. This mode bypasses per-band gain, mute, and delay settings.

When boosting frequencies, set **Preamp** to a negative value to leave headroom. The EQ does not compensate for boosts automatically. The limiter controls digital peaks and cannot limit amplifier power.

## Requirements and limitations

- Windows x64, WASAPI-compatible devices, and a two-channel input.
- Windows mix format of Float32 at 44.1–192 kHz. The output sample rate must be at least as high as the input sample rate.
- The crossover supports 4- or 8-channel outputs. Full-range mode supports 2, 4, 6, or 8 channels. A 5.1 (6-channel) output works only in full-range mode.
- **Auto** uses the Windows output sample rate. WASAPI upsamples the input when necessary. Aureon does not downsample or change the driver format.
- ASIO, WASAPI exclusive mode, and VST are unsupported. FIR convolution is available.

## Building from source

Install CMake 3.20 or later, Visual Studio with the C++ build tools, and the Windows SDK. The project uses C++20 and a Win32/GDI+ interface.

```powershell
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

With the Visual Studio generator, the executable is `build/Release/AureonVirtualXover.exe`. The CMake target is `UniversalAudioDSP`.

To build the optional audio diagnostics utility, run the following command.

```powershell
cmake --build build --config Release --target AudioInitProbe
```

## Settings and startup

Aureon stores settings in `%LOCALAPPDATA%\UniversalAudioDSP\settings.ini`. The directory retains its original name for compatibility. Exporting a PEQ preset saves only the equalizer settings. To back up all settings, exit Aureon completely and copy `settings.ini`.

| Command-line option | Effect |
| --- | --- |
| `--tray` | Start in the system tray with the main window hidden. |
| `--no-autostart` | Skip automatic DSP startup for this session. |

Closing or minimizing the window hides Aureon in the system tray while audio processing continues. To quit, choose **Exit** from the tray menu or hold the round power button for two seconds.

## Source layout

| Path | Purpose |
| --- | --- |
| `src/main.cpp`, `src/Win32Gui.*` | Startup, main window, devices, and settings |
| `src/AudioBridge.*` | WASAPI capture and playback |
| `src/LiveDSP.*`, `src/DSPProcessor.*` | Audio processing chain and crossover |
| `src/ParametricEQ.*`, `src/EqualizerPanel.*`, `src/EqualizerSettings.*` | Parametric EQ, controls, and settings storage |
| `src/TiltFilter.h`, `src/Loudness.h`, `src/ProtectionDSP.h`, `src/ChannelDelay.h` | Additional audio processing |
| `src/SpectrumAnalyzer.*` | FFT spectrum analyzer |
| `src/Localization.*`, `src/LocalizationUi.h` | Interface translations |
| `tests/` | DSP tests, localization checks, and diagnostics |

## Reporting issues

Include the application version or commit, Windows version, audio devices and drivers, crossover mode, input and output formats, steps to reproduce the issue, and the exact error message. For audio problems, attach your PEQ settings and a screenshot showing the output routing.

## License

Copyright (c) 2026 Aureon Virtual Xover contributors.

Aureon Virtual Xover is distributed under the [MIT License](LICENSE). See [Third-party notices](THIRD_PARTY_NOTICES.md) for details about external components.
