cmake_minimum_required(VERSION 3.25)
project(Gaster_rr LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ── vcpkg toolchain ───────────────────────────────────────────────────────────
# Set VCPKG_ROOT before configuring, or pass -DCMAKE_TOOLCHAIN_FILE=
# Example (PowerShell):
#   cmake -B build -S . `
#     -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" `
#     -DVCPKG_TARGET_TRIPLET=x64-windows-static `
#     -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release

# ── Dependencies (vcpkg) ──────────────────────────────────────────────────────
find_package(imgui CONFIG REQUIRED)        # imgui[dx11-binding,win32-binding]
find_package(nlohmann_json CONFIG REQUIRED)

# ── Gather sources ────────────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp
    src/memory.cpp
    src/resolver.cpp
    src/gom.cpp
    src/entity_reader.cpp
    src/overlay.cpp
    src/config.cpp
    src/esp.cpp
    src/aim.cpp
    src/radar.cpp
)

# ── Executable ────────────────────────────────────────────────────────────────
add_executable(${PROJECT_NAME} WIN32 ${SOURCES})

target_include_directories(${PROJECT_NAME} PRIVATE include)

target_link_libraries(${PROJECT_NAME} PRIVATE
    imgui::imgui
    nlohmann_json::nlohmann_json
    d3d11
    dxgi
    dwmapi
    ntdll
)

# ── Compiler options (MSVC) ───────────────────────────────────────────────────
if (MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W4         # high warning level
        /WX-        # warnings not errors (for imgui internals)
        /MP         # parallel compilation
        /O2         # optimise for speed in Release
        /Oi         # intrinsic functions
        /GS-        # no security cookies (optional — remove if policy requires it)
        /arch:AVX2  # modern CPU target
    )
    # Disable RTTI and exceptions to match IL2CPP runtime expectations
    # Remove /EHsc / /GR if your codebase doesn't need them
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _CRT_SECURE_NO_WARNINGS
    )
    # Subsystem: Windows (WinMain entry)
    set_target_properties(${PROJECT_NAME} PROPERTIES
        LINK_FLAGS "/SUBSYSTEM:WINDOWS"
    )
endif()

# ── Post-build: copy config folder next to .exe ───────────────────────────────
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/config"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/config"
    COMMENT "Copying config/ to output directory"
)
