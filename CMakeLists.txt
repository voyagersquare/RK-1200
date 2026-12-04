cmake_minimum_required(VERSION 3.22)

project(RK1200 VERSION 0.3.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# One self-contained .exe on Windows: link the C runtime statically.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(RK1200_BUILD_APP   "Build the JUCE desktop application" ON)
option(RK1200_BUILD_TESTS "Build the core unit tests" ON)

# ---------------------------------------------------------------------------
# Core: sampler / sequencer / DSP. No JUCE dependency, unit tested.
# ---------------------------------------------------------------------------
add_library(rk1200_core STATIC
    src/core/Constants.h
    src/core/Lockfree.h
    src/core/Sample.h       src/core/Sample.cpp
    src/core/Dsp.h          src/core/Dsp.cpp
    src/core/Sequence.h     src/core/Sequence.cpp
    src/core/Input.h        src/core/Input.cpp
    src/core/Mixer.h        src/core/Mixer.cpp
    src/core/Engine.h       src/core/Engine.cpp
    src/core/ProjectState.h
    src/core/Firmware.h     src/core/Firmware.cpp
    src/core/OfflineRender.h src/core/OfflineRender.cpp)
target_include_directories(rk1200_core PUBLIC src)
set_target_properties(rk1200_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(rk1200_core PRIVATE /W4 /fp:fast)
else()
    target_compile_options(rk1200_core PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(RK1200_BUILD_TESTS)
    enable_testing()
    add_executable(rk1200_tests tests/CoreTests.cpp)
    target_link_libraries(rk1200_tests PRIVATE rk1200_core)
    add_test(NAME core COMMAND rk1200_tests)
    add_executable(rk1200_firmware_tests tests/FirmwareTests.cpp)
    target_link_libraries(rk1200_firmware_tests PRIVATE rk1200_core)
    add_test(NAME firmware COMMAND rk1200_firmware_tests)
endif()

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
if(RK1200_BUILD_APP)
    set(RK1200_JUCE_DIR "" CACHE PATH "Optional path to a local JUCE checkout")
    if(RK1200_JUCE_DIR)
        add_subdirectory(${RK1200_JUCE_DIR} ${CMAKE_BINARY_DIR}/juce EXCLUDE_FROM_ALL)
    else()
        include(FetchContent)
        FetchContent_Declare(juce
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        8.0.17-security
            GIT_SHALLOW    ON)
        FetchContent_MakeAvailable(juce)
    endif()

    add_subdirectory(src/app)
endif()
