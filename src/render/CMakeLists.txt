# DirectX 12 presentation library (Windows / MSVC).
# Intended to be pulled in via add_subdirectory(src/render) from the root later,
# or via the standalone project in src/platform/CMakeLists.txt.

if(NOT WIN32)
  message(STATUS "gsg_render: skipped (DirectX 12 / Windows only)")
  return()
endif()

add_library(gsg_render
  src/renderer.cpp
  src/globe_gpu.cpp
  src/battle_gpu.cpp
  src/land_patch_loader.cpp
)
add_library(gsg::render ALIAS gsg_render)

# battle_gpu.hpp reads the battle scene format (gsg/tactical/gpu_frame.hpp,
# header only; no link dependency on the battle library).
target_include_directories(gsg_render
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../tactical/include
)

target_compile_features(gsg_render PUBLIC cxx_std_20)

target_compile_definitions(gsg_render
  PUBLIC
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)

target_link_libraries(gsg_render
  PUBLIC
    d3d12
    dxgi
    dxguid
    d3dcompiler
)

if(MSVC)
  target_compile_options(gsg_render PRIVATE /W4 /permissive- /Zc:__cplusplus)
endif()
