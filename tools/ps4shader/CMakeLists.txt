# ps4shader: translates the PS4 release's shaders (GCN programs in Gnm shader files) to
# Metal (and SPIR-V for the Vulkan renderer) with shadPS4's shader recompiler
# (GPL-2.0-or-later), then SPIRV-Cross.
cmake_minimum_required(VERSION 3.20)
project(ps4shader CXX C)
if(APPLE)
    enable_language(OBJC)
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SHADPS4_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../extern/reference/ps4/shadPS4" CACHE PATH "shadPS4 checkout")
set(SPIRV_CROSS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../extern/reference/ps4/SPIRV-Cross" CACHE PATH "SPIRV-Cross checkout")
set(EXT "${SHADPS4_DIR}/externals")

set(SIRIT_USE_SYSTEM_SPIRV_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory("${EXT}/sirit" sirit EXCLUDE_FROM_ALL)
target_compile_options(sirit PRIVATE -include cstdlib)
add_subdirectory("${EXT}/fmt" fmt EXCLUDE_FROM_ALL)
set(SPIRV_CROSS_CLI OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_CPP OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_REFLECT OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_C_API OFF CACHE BOOL "" FORCE)
set(SPIRV_CROSS_ENABLE_UTIL OFF CACHE BOOL "" FORCE)
add_subdirectory("${SPIRV_CROSS_DIR}" spirv-cross EXCLUDE_FROM_ALL)

file(GLOB_RECURSE RECOMPILER_SOURCES CONFIGURE_DEPENDS "${SHADPS4_DIR}/src/shader_recompiler/*.cpp")
# Replaced by flatten_userdata.cpp here: upstream's builds x86 code at run time.
list(FILTER RECOMPILER_SOURCES EXCLUDE REGEX "flatten_extended_userdata_pass\\.cpp$")
add_library(shadps4_recompiler STATIC ${RECOMPILER_SOURCES}
    "${SHADPS4_DIR}/src/video_core/amdgpu/pixel_format.cpp"
    stubs/stubs.cpp
    flatten_userdata.cpp)
# The stubs come first, so they stand in for the emulator's own headers of those names.
target_include_directories(shadps4_recompiler PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/stubs"
    "${SHADPS4_DIR}/src"
    "${SHADPS4_DIR}"
    "${EXT}/ext-boost"
    "${EXT}/magic_enum/include"
    "${EXT}/half/include"
    "${EXT}/sirit/externals/SPIRV-Headers/include")
target_link_libraries(shadps4_recompiler PUBLIC sirit fmt::fmt)
target_compile_definitions(shadps4_recompiler PUBLIC BOOST_ASIO_STANDALONE)
target_compile_options(shadps4_recompiler PRIVATE -w)

add_executable(ps4shader main.cpp)
target_link_libraries(ps4shader PRIVATE shadps4_recompiler spirv-cross-msl spirv-cross-glsl spirv-cross-core)
if(WIN32)
    # llvm-mingw's libc++ and libunwind linked in, so it runs without the toolchain on PATH.
    target_link_options(ps4shader PRIVATE -static)
endif()

# mtlcheck: compiles translated .metal files the way the game does (macOS only).
if(APPLE)
    add_executable(mtlcheck mtlcheck.m)
    set_source_files_properties(mtlcheck.m PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    target_link_libraries(mtlcheck PRIVATE "-framework Metal" "-framework Foundation")
endif()
