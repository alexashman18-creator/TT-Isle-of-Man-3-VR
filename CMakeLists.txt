cmake_minimum_required(VERSION 3.20)
project(TT3VR VERSION 0.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_definitions(-DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_CRT_SECURE_NO_WARNINGS)

add_library(minhook STATIC
    extern/minhook/src/buffer.c
    extern/minhook/src/hook.c
    extern/minhook/src/trampoline.c
    extern/minhook/src/hde/hde32.c
    extern/minhook/src/hde/hde64.c
)
target_include_directories(minhook PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/extern/minhook/include)

# Phase 1: Camera & stereo offset feasibility test
add_library(TT3VRTest SHARED
    src/dllmain.cpp
    src/logging.cpp
    src/config.cpp
    src/vr_test_mod.cpp
)
target_include_directories(TT3VRTest PRIVATE src)
target_link_libraries(TT3VRTest PRIVATE minhook)

# Phase 2+: Native OpenXR + DX11 VR mod
add_library(TT3VR SHARED
    src/vr/vr_dllmain.cpp
    src/logging.cpp
    src/vr/vr_config.cpp
    src/vr/openxr_d3d11.cpp
    src/vr/vr_input.cpp
    src/vr/vr_crash.cpp
    src/vr/vr_foveated.cpp
    src/vr/vr_hands.cpp
    src/vr/vr_haptics.cpp
    src/vr/vr_menu.cpp
    src/vr/vr_mod.cpp
)
target_include_directories(TT3VR PRIVATE src extern/openxr/include)
target_link_libraries(TT3VR PRIVATE minhook d3d11 dxgi)

foreach(target TT3VRTest TT3VR)
    if(MINGW)
        target_compile_options(${target} PRIVATE -Wall -Wextra -O2)
        target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--kill-at)
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /W4 /O2)
        set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
    set_target_properties(${target} PROPERTIES PREFIX "" SUFFIX ".asi")
endforeach()
