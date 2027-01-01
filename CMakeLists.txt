
cmake_minimum_required(VERSION 3.20)

project(UniversalAudioDSP
    VERSION 0.4.3
    LANGUAGES CXX RC
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AUREON_STATIC_RUNTIME "Link the MSVC runtime statically for portable releases" OFF)
if(MSVC AND AUREON_STATIC_RUNTIME)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

configure_file(src/AppResources.rc.in ${CMAKE_CURRENT_BINARY_DIR}/AppResources.rc @ONLY)

add_executable(UniversalAudioDSP WIN32
    ${CMAKE_CURRENT_BINARY_DIR}/AppResources.rc
    src/main.cpp
    src/AudioBridge.h
    src/AudioBridge.cpp
    src/Biquad.h
    src/Biquad.cpp
    src/DSPProcessor.h
    src/DSPProcessor.cpp
    src/DSPSettings.h
    src/LiveDSP.h
    src/LiveDSP.cpp
    src/FirConvolver.cpp
    src/Localization.cpp
    src/ParametricEQ.cpp
    src/SpectrumAnalyzer.cpp
    src/EqualizerSettings.cpp
    src/EqualizerPanel.cpp
)

target_sources(UniversalAudioDSP PRIVATE
    src/Win32Gui.h
    src/Win32Gui.cpp
)

target_compile_definitions(UniversalAudioDSP PRIVATE AUREON_VERSION=L"v${PROJECT_VERSION}")

target_link_libraries(UniversalAudioDSP PRIVATE
    comctl32
    comdlg32
    gdiplus
    uxtheme
    shell32
    ole32
    uuid
    propsys
    advapi32
    avrt
)

if(MSVC)
    target_compile_options(UniversalAudioDSP PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(UniversalAudioDSP PRIVATE
        -Wall
        -Wextra
    )
endif()

include(CTest)
add_executable(AudioInitProbe EXCLUDE_FROM_ALL tests/AudioInitProbe.cpp)
target_link_libraries(AudioInitProbe PRIVATE ole32 uuid advapi32)
if(MSVC)
    target_compile_options(AudioInitProbe PRIVATE /EHsc /utf-8)
endif()
if(BUILD_TESTING)
    add_executable(FirTests tests/FirTests.cpp src/FirConvolver.cpp)
    target_include_directories(FirTests PRIVATE src)
    if(MSVC)
        target_compile_options(FirTests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME FirTests COMMAND FirTests)
    add_executable(EqualizerTests tests/EqualizerTests.cpp src/Localization.cpp src/ParametricEQ.cpp
        src/Biquad.cpp src/DSPProcessor.cpp src/LiveDSP.cpp src/SpectrumAnalyzer.cpp src/FirConvolver.cpp)
    target_include_directories(EqualizerTests PRIVATE src)
    if(MSVC)
        target_compile_options(EqualizerTests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME EqualizerTests COMMAND EqualizerTests)

    add_executable(LocalizationUiTests tests/LocalizationUiTests.cpp src/Localization.cpp)
    target_include_directories(LocalizationUiTests PRIVATE src)
    target_link_libraries(LocalizationUiTests PRIVATE comctl32)
    if(MSVC)
        target_compile_options(LocalizationUiTests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME LocalizationUiTests COMMAND LocalizationUiTests)
endif()

set_target_properties(UniversalAudioDSP PROPERTIES OUTPUT_NAME "AureonVirtualXover")

if(BUILD_TESTING)
    add_executable(DspBenchmark EXCLUDE_FROM_ALL tests/DspBenchmark.cpp src/ParametricEQ.cpp
        src/Biquad.cpp src/DSPProcessor.cpp src/LiveDSP.cpp src/SpectrumAnalyzer.cpp src/FirConvolver.cpp)
    target_include_directories(DspBenchmark PRIVATE src)
endif()
