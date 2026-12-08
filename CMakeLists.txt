cmake_minimum_required(VERSION 3.20)

project(ViceMon VERSION 1.0.1 LANGUAGES C CXX)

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

add_library(imgui_dx11 STATIC
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
target_link_libraries(imgui_dx11 PUBLIC imgui_core)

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
    src/version.h
    assets/vicemon_asi.rc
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

target_compile_definitions(ViceMon PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    VICEMON_ENABLE_WAYPOINTS=$<BOOL:${VICEMON_ENABLE_WAYPOINTS}>
)

if(MSVC)
    target_compile_options(ViceMon PRIVATE /W4 /permissive- /EHsc)
endif()

target_link_libraries(ViceMon PRIVATE
    minhook
    imgui_dx12
    d3d12.lib
    dxgi.lib
    dxguid.lib
    advapi32.lib
)

add_executable(ViceMonLauncher WIN32
    src/launcher_main.cpp
    src/launcher_core.h
    src/launcher_gui.h
    src/launcher_gui.cpp
    src/reports.h
    src/reports.cpp
    src/config.h
    src/config.cpp
    src/version.h
    assets/vicemon.rc
)

target_compile_definitions(ViceMonLauncher PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    VICEMON_ENABLE_WAYPOINTS=$<BOOL:${VICEMON_ENABLE_WAYPOINTS}>
)

if(MSVC)
    target_compile_options(ViceMonLauncher PRIVATE /W4 /permissive- /EHsc)
endif()

target_link_libraries(ViceMonLauncher PRIVATE
    imgui_dx11
    d3d11.lib
    dxgi.lib
    windowscodecs.lib
    ole32.lib
    comdlg32.lib
    shell32.lib
    user32.lib
    gdi32.lib
    dwmapi.lib
    advapi32.lib
)
