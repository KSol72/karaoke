cmake_minimum_required(VERSION 3.29)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(Karaoke VERSION 1.4.2)

set(CORE_SOURCES
    src/core/Judge.cpp
    src/core/LyricMatch.cpp
    src/core/LyricScanner.cpp
    src/core/MicCapture.cpp
    src/core/Session.cpp
    src/core/SpeechEngine.cpp
)

add_library(${PROJECT_NAME} SHARED
    ${CORE_SOURCES}
    src/Charts.cpp
    src/Download.cpp
    src/LyricHud.cpp
    src/Online.cpp
    src/ScanPopup.cpp
    src/SongScan.cpp
    src/main.cpp
)

# These do not use Geode, and need Windows headers in a certain order.
set_source_files_properties(${CORE_SOURCES} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
# Visual C++ 2022 crashes when it optimizes these.
if (MSVC)
    set_source_files_properties(src/Download.cpp src/Online.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_OPTIONS "/Od;/Ob0")
endif()

# Without this, std::mutex crashes on computers with an older Visual C++ runtime.
target_compile_definitions(${PROJECT_NAME} PRIVATE _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)

target_link_libraries(${PROJECT_NAME} ole32 sapi)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Unable to find Geode SDK! Please define GEODE_SDK environment variable to point to Geode")
else()
    message(STATUS "Found Geode: $ENV{GEODE_SDK}")
endif()

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)

# Finds the lyrics in a song. Built into the mod, so there is nothing to install.
# To use a copy that is already on this computer, set CPM_whisper.cpp_SOURCE.
# Building the graphics card part needs the Vulkan SDK, or the parts of it that
# build.bat points to. Players only need their graphics driver.
CPMAddPackage(
    NAME whisper.cpp
    GITHUB_REPOSITORY ggml-org/whisper.cpp
    GIT_TAG v1.9.6
    OPTIONS
        "BUILD_SHARED_LIBS OFF" "WHISPER_BUILD_TESTS OFF" "WHISPER_BUILD_EXAMPLES OFF" "WHISPER_BUILD_SERVER OFF"
        "GGML_OPENMP OFF" "GGML_NATIVE OFF" "GGML_VULKAN ON"
        # LyricScanner::supported checks for these before it is used.
        "GGML_AVX ON" "GGML_AVX2 ON" "GGML_FMA ON" "GGML_F16C ON" "GGML_BMI2 ON"
)
target_link_libraries(${PROJECT_NAME} whisper delayimp)
# Not every computer has this one, and without this the mod would not load there.
target_link_options(${PROJECT_NAME} PRIVATE /DELAYLOAD:vulkan-1.dll)
# The engine has a C interface, but errors from the driver still come through it.
set_source_files_properties(src/core/LyricScanner.cpp PROPERTIES COMPILE_OPTIONS "/EHc-")

setup_geode_mod(${PROJECT_NAME})
