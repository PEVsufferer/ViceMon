cmake_minimum_required(VERSION 3.20)

project(ViceMon VERSION 1.1.0 LANGUAGES C CXX)

# One version source: project(VERSION) (+ prerelease suffix) -> build/gen/version.h, used by code, version.rc and packaging.
set(VICEMON_VERSION_SUFFIX "")
configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/gen/version.h" @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/gen")

option(VICEMON_ENABLE_WAYPOINTS "Enable experimental AOB scene/waypoint subsystem" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Enforce static MSVC runtime (/MT in Release, /MTd in Debug) across all targets
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(minhook)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.93.1
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_core STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
)

target_include_directories(imgui_core PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)

add_library(imgui_dx12 STATIC
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp"
)
target_link_libraries(imgui_dx12 PUBLIC imgui_core)

add_library(ViceMon SHARED
    src/dllmain.cpp
    src/config.h
    src/config.cpp
    src/telemetry.h
    src/telemetry.cpp
    src/overlay.h
    src/overlay.cpp
    src/dxgi_hook.h
    src/dxgi_hook.cpp
    src/exporter.h
    src/exporter.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/gen/version.h
    src/version.rc
)

if(VICEMON_ENABLE_WAYPOINTS)
    target_sources(ViceMon PRIVATE
        src/scene_control.h
        src/scene_control.cpp
    )
endif()

set_target_properties(ViceMon PROPERTIES
    OUTPUT_NAME "ViceMon"
    PREFIX ""
    SUFFIX ".asi"
)

target_include_directories(ViceMon PRIVATE third_party/vise)

target_compile_definitions(ViceMon PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    VICEMON_ENABLE_WAYPOINTS=$<BOOL:${VICEMON_ENABLE_WAYPOINTS}>
)

if(MSVC)
    target_compile_options(ViceMon PRIVATE /W4 /WX /permissive- /EHsc)
    # Loaded at process start: don't pull Direct3D in before the host does.
    target_link_options(ViceMon PRIVATE /DELAYLOAD:d3d12.dll /DELAYLOAD:dxgi.dll)
endif()

target_link_libraries(ViceMon PRIVATE
    minhook
    imgui_dx12
    d3d12.lib
    dxgi.lib
    dxguid.lib
    advapi32.lib
    delayimp.lib
)

enable_testing()
add_executable(asi_load_test tests/asi_load_test.cpp)
target_include_directories(asi_load_test PRIVATE third_party/vise)
if(MSVC)
    target_compile_options(asi_load_test PRIVATE /W4 /WX /permissive- /EHsc)
endif()
add_dependencies(asi_load_test ViceMon)
add_test(NAME asi_load COMMAND asi_load_test $<TARGET_FILE:ViceMon>)
