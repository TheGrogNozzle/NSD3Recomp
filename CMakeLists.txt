cmake_minimum_required(VERSION 3.24)
project(NSD3Recomp LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)   # the Metal driver (src/gfx/metal/nvn_metal.mm)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Windows is LLP64 (`long` is 32 bits); the game is written for LP64 (64 bits, as on the
# Switch, macOS and Linux). Every file is compiled through tools/lp64_launcher.py, which
# turns the project's own `long` into `long long` and leaves system headers alone.
if(WIN32)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(CMAKE_C_COMPILER_LAUNCHER "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/lp64_launcher.py")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/lp64_launcher.py")
    # MinGW lays out bit-fields of mixed types the Microsoft way; the game's structures
    # (ActorCommonData and others, checked by the decomp's layout asserts) need the
    # GCC/Switch layout. Windows' own structures use bit-fields of one type, which come
    # out the same either way.
    add_compile_options(-mno-ms-bitfields)
    # A rewritten (64-bit) long going into a Windows structure's own 32-bit long, such
    # as timespec.tv_nsec, is narrowing to C++; the values fit.
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-c++11-narrowing>)
endif()

# A private copy of the C++ standard library.
#
# The game defines the global operator new and delete on its own heap, as it does on
# the Switch, where the C++ library is linked into the program. With the system's
# shared C++ library that cannot work: either the system's libraries end up
# allocating from the game's heap, or memory allocated on one side is freed on the
# other. So this program gets its own static C++ library, built against the same
# headers, and shares no C++ symbols with the system. It comes from an LLVM
# installation (on macOS: `brew install llvm`; on Ubuntu:
# `apt install libc++-18-dev libc++abi-18-dev`, root /usr/lib/llvm-18).
# On Windows the llvm-mingw toolchain's own libc++ is used, linked statically (-static
# below): a Windows program's symbols are never shared with the system's DLLs.
if(WIN32)
    set(D3_LIBCXX_LIB "")
elseif(APPLE)
    set(_libcxx_root "/opt/homebrew/opt/llvm")
else()
    # Debian and Ubuntu's newest /usr/lib/llvm-*, if any (the Linux release names its own).
    set(_libcxx_root "")
    file(GLOB _llvm_roots "/usr/lib/llvm-*")
    if(_llvm_roots)
        list(SORT _llvm_roots COMPARE NATURAL ORDER DESCENDING)
        list(GET _llvm_roots 0 _libcxx_root)
    endif()
endif()
if(NOT WIN32)
set(D3_LIBCXX_ROOT "${_libcxx_root}" CACHE PATH "LLVM installation providing a static libc++")
# Homebrew keeps the archives in lib/c++/, Debian and Ubuntu in lib/, LLVM's own release
# (the Linux release's toolchain) in lib/<target>/.
set(D3_LIBCXX_LIB "")
file(GLOB _libcxx_target_dirs "${D3_LIBCXX_ROOT}/lib/*-linux-gnu")
foreach(_dir "${D3_LIBCXX_ROOT}/lib/c++" "${D3_LIBCXX_ROOT}/lib" ${_libcxx_target_dirs})
    if(NOT D3_LIBCXX_LIB AND EXISTS "${_dir}/libc++.a")
        set(D3_LIBCXX_LIB "${_dir}")
    endif()
endforeach()
if(NOT D3_LIBCXX_LIB)
    message(FATAL_ERROR "No static libc++ in ${D3_LIBCXX_ROOT}. Install LLVM's libc++ (macOS: brew install llvm; "
        "Ubuntu: apt install libc++-18-dev libc++abi-18-dev) or set D3_LIBCXX_ROOT.")
endif()
add_compile_options(
    "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:-nostdinc++>"
    "$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:SHELL:-isystem ${D3_LIBCXX_ROOT}/include/c++/v1>")
endif()

option(D3_NO_SWITCH "Build offline from desktop v1 inputs, without the Switch executable or RomFS" OFF)
option(D3_DEDICATED_PROBE "Build only the private, no-network dedicated simulation probe" OFF)
if(D3_DEDICATED_PROBE AND (NOT D3_NO_SWITCH OR WIN32))
    message(FATAL_ERROR "The dedicated probe requires a POSIX PS4-backed desktop build (D3_NO_SWITCH=ON)")
endif()
option(D3_HEADLESS_HOST "Build a headless LAN host: no window or sound, hosts Local Communication and enters the game by itself" OFF)
if(D3_HEADLESS_HOST AND D3_DEDICATED_PROBE)
    message(FATAL_ERROR "D3_HEADLESS_HOST and D3_DEDICATED_PROBE are separate builds")
endif()
option(D3_PCM_BANKS "Do not use executable-derived FMOD Vorbis setups; use PCM banks" OFF)
include(cmake/Decomp.cmake)
# This branch builds game version 2.7.7 (the decomp's dev branch); the 2.6.2 branches of
# both repositories build 2.6.2. 2.7.7 ships no debug file, so symbol names and addresses
# come from the decomp's data/2.7.7 folder and data sizes from the 2.6.2 debug file.
# Where the game's data is read from by default. Never inside version control.
if(D3_NO_SWITCH)
    set(_default_game_dir "${PROJECT_SOURCE_DIR}/game/desktop-v1")
    set(_default_save_dir "${PROJECT_SOURCE_DIR}/save/desktop-v1")
else()
    set(_default_game_dir "${PROJECT_SOURCE_DIR}/game/2.7.7")
    set(_default_save_dir "${PROJECT_SOURCE_DIR}/save/2.7.7")
endif()
set(D3_GAME_DIR "${_default_game_dir}" CACHE PATH "Private runtime asset directory for the selected profile")
if(NOT EXISTS "${D3_DECOMP_ROOT}/data/2.7.7/functions.csv")
    message(FATAL_ERROR "The decomp at ${D3_DECOMP_ROOT} has no data/2.7.7: this branch builds 2.7.7, "
        "so check out the decomp's dev branch there (for 2.6.2, use the 2.6.2 branch of both repositories).")
endif()
# Target d3_decomp: the decomp's sources (game and middleware).
include(cmake/DecompSources.cmake)

# The host program is defined at the end of this file, once every part exists.

# The platform layer: everything that replaces the Switch underneath the game.
file(GLOB_RECURSE D3_PLATFORM_SOURCES CONFIGURE_DEPENDS
    src/nn/*.c src/nn/*.cpp src/gfx/*.c src/gfx/*.cpp
    src/libc/*.c src/replace/*.c src/host/unimplemented.c src/host/crash.c src/host/window.cpp src/host/audio.cpp
    src/host/mod_settings.cpp src/host/startup.cpp src/host/pack.cpp src/host/restart.cpp
    src/gfx/*.mm)
# The renderer: Metal on macOS, Vulkan elsewhere (src/gfx/vulkan/; it needs only the
# Vulkan headers, the GPU driver supplies the rest). Without the headers a stand-in with
# the same entry points leaves the do-nothing driver to run alone (src/gfx/headless/).
list(FILTER D3_PLATFORM_SOURCES EXCLUDE REGEX "/src/gfx/(metal|headless|vulkan)/")
# D3_MAC_VULKAN=ON draws with the Vulkan renderer on macOS too, through MoltenVK (Homebrew's
# molten-vk, vulkan-loader and vulkan-headers), to test it without a Windows or Linux machine.
# Run with SDL_VULKAN_LIBRARY=/opt/homebrew/lib/libvulkan.dylib.
option(D3_MAC_VULKAN "macOS: draw with the Vulkan renderer through MoltenVK (for testing it)" OFF)
if(NOT APPLE OR D3_MAC_VULKAN)
    file(GLOB _vk_headers "${PROJECT_SOURCE_DIR}/build/win-tools/vulkan-headers/*/include")
    find_path(D3_VULKAN_INCLUDE vulkan/vulkan.h HINTS ${_vk_headers}
        DOC "Folder holding vulkan/vulkan.h (Vulkan-Headers, the Vulkan SDK, or libvulkan-dev)")
endif()
if(D3_DEDICATED_PROBE)
    list(APPEND D3_PLATFORM_SOURCES src/gfx/headless/nvn_headless.cpp src/host/dedicated_probe.cpp)
elseif(D3_HEADLESS_HOST)
    message(STATUS "Renderer: none (headless LAN host)")
    list(APPEND D3_PLATFORM_SOURCES src/gfx/headless/nvn_headless.cpp)
elseif(APPLE AND NOT D3_MAC_VULKAN)
    list(APPEND D3_PLATFORM_SOURCES src/gfx/metal/nvn_metal.mm)
elseif(D3_VULKAN_INCLUDE)
    message(STATUS "Renderer: Vulkan (headers in ${D3_VULKAN_INCLUDE})")
    list(APPEND D3_PLATFORM_SOURCES src/gfx/vulkan/nvn_vulkan.cpp)
else()
    message(STATUS "Renderer: none (no Vulkan headers found; set D3_VULKAN_INCLUDE)")
    list(APPEND D3_PLATFORM_SOURCES src/gfx/headless/nvn_headless.cpp)
endif()
# Default entry points of the do-nothing graphics driver, from the decomp's NVN header.
set(D3_NVN_NULL "${CMAKE_BINARY_DIR}/generated/nvn_null_defaults.c")
# NSDiablo3Decomp's bootstrap writes the entry-point names to this file instead of the header.
set(_nvn_entries "${D3_DECOMP_ROOT}/src/X/Common/generated-game-data/nvn_entry_points.inc")
if(NOT EXISTS "${_nvn_entries}")
    set(_nvn_entries "")
endif()
add_custom_command(OUTPUT "${D3_NVN_NULL}"
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/gen_nvn_null.py" "${D3_DECOMP_ROOT}" "${D3_NVN_NULL}"
    DEPENDS tools/gen_nvn_null.py "${D3_DECOMP_ROOT}/src/NintendoSDK/Include/nvn/nvn_CppFuncPtrImpl.h"
            "${D3_DECOMP_ROOT}/src/NintendoSDK/Include/nvn/nvn_Cpp.h" ${_nvn_entries}
    COMMENT "Generating the do-nothing graphics driver's entry points")
add_library(d3_platform OBJECT ${D3_PLATFORM_SOURCES} "${D3_NVN_NULL}")
if(WIN32)
    # POSIX names MinGW lacks (pread, gmtime_r, ...), for this repository's own code.
    target_compile_options(d3_platform PRIVATE -include "${PROJECT_SOURCE_DIR}/src/compat/win32/d3_posix.h")
    target_include_directories(d3_platform PRIVATE src/compat/win32)
endif()
# Window and input. SDL2 must be installed (on macOS: Homebrew's sdl2).
find_package(SDL2 REQUIRED)
target_include_directories(d3_platform PRIVATE src)
if(NOT D3_DEDICATED_PROBE AND NOT D3_HEADLESS_HOST AND (NOT APPLE OR D3_MAC_VULKAN) AND D3_VULKAN_INCLUDE)
    target_include_directories(d3_platform PRIVATE "${D3_VULKAN_INCLUDE}")
    target_compile_definitions(d3_platform PRIVATE D3_VULKAN)
endif()
target_link_libraries(d3_platform PRIVATE SDL2::SDL2)
if(D3_DEDICATED_PROBE)
    target_compile_definitions(d3_platform PRIVATE D3_DEDICATED_PROBE=1)
endif()
set_source_files_properties(src/gfx/metal/nvn_metal.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
# Where saves go until milestone 7 settles it. Ignored by git.
set(D3_SAVE_DIR "${_default_save_dir}" CACHE PATH "Folder for save data")
# Translated shaders, made from the player's own game data. Ignored by git.
set(D3_SHADER_CACHE "${PROJECT_SOURCE_DIR}/cache/shaders-2.7.7" CACHE PATH "Folder for translated shaders")
# PS4 shaders translated by tools/ps4shader, named after the Switch shaders they replace.
# Empty: the Switch shaders only. The environment's D3_PS4_SHADERS overrides it.
set(D3_PS4_SHADERS "" CACHE PATH "Folder of PS4 shaders translated by tools/ps4shader (empty: none)")
target_compile_definitions(d3_platform PRIVATE D3_DEFAULT_GAME_DIR="${D3_GAME_DIR}" D3_DEFAULT_SAVE_DIR="${D3_SAVE_DIR}"
    D3_DEFAULT_SHADER_CACHE="${D3_SHADER_CACHE}" D3_DEFAULT_PS4_SHADERS="${D3_PS4_SHADERS}")
# The PS4 pack (D3_PS4_PACK, cmake/DecompSources.cmake): tools/ps4/ps4pack.py writes the chosen
# parts to the save folder's loose/ when the choice (or the tool) changes, deleting the files
# of parts no longer chosen; with none chosen, a pack made before is removed.
if(D3_NO_SWITCH)
    include(cmake/DesktopPack.cmake)
else()
    string(MD5 _ps4_key "${D3_PS4_PACK}|${D3_PS4_DIR}|${D3_SAVE_DIR}")
    set(_ps4_stamp "${CMAKE_BINARY_DIR}/ps4pack-${_ps4_key}.stamp")
    file(GLOB _ps4_old_stamps "${CMAKE_BINARY_DIR}/ps4pack-*.stamp")
    list(REMOVE_ITEM _ps4_old_stamps "${_ps4_stamp}")
    if(_ps4_old_stamps)
        file(REMOVE ${_ps4_old_stamps})
    endif()
    if(D3_PS4_PACK)
        set(_ps4_dir "${D3_PS4_DIR}")
        if(NOT _ps4_dir)
            set(_ps4_dir "${PROJECT_SOURCE_DIR}/game/ps4")
        endif()
        # Either the game folder holding CPKs/, or a folder holding the base game's and the
        # update's side by side (ps4pack.py reads the base, then the update's archives and patches).
        file(GLOB _ps4_games "${_ps4_dir}/*/CPKs")
        if(NOT EXISTS "${_ps4_dir}/CPKs" AND NOT _ps4_games)
            message(FATAL_ERROR "D3_PS4_PACK needs your PS4 copy in D3_PS4_DIR (or game/ps4): the folder holding CPKs/, or one holding the base game's and the update's folders; ${_ps4_dir} has neither")
        endif()
        set(_ps4_args --ps4 "${_ps4_dir}")
        string(REPLACE "," ";" _ps4_parts "${D3_PS4_PACK}")
        foreach(_part IN LISTS _ps4_parts)
            string(TOLOWER "${_part}" _part)
            if(NOT _part MATCHES "^(textures|video|sound|fonts)$")
                message(FATAL_ERROR "D3_PS4_PACK: '${_part}' is not Textures, Video, Sound or Fonts")
            endif()
            list(APPEND _ps4_args "--${_part}")
        endforeach()
        message(STATUS "Mod: PS4 pack (${D3_PS4_PACK}) from ${_ps4_dir}")
    elseif(EXISTS "${D3_SAVE_DIR}/loose/ps4pack.txt")
        set(_ps4_args --remove)
    endif()
    if(_ps4_args)
        add_custom_command(OUTPUT "${_ps4_stamp}"
            COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tools/ps4/ps4pack.py" ${_ps4_args} --out "${D3_SAVE_DIR}/loose"
            COMMAND ${CMAKE_COMMAND} -E touch "${_ps4_stamp}"
            DEPENDS "${PROJECT_SOURCE_DIR}/tools/ps4/ps4pack.py"
            COMMENT "PS4 pack: ${_ps4_args}"
            USES_TERMINAL VERBATIM)
        add_custom_target(d3_ps4_pack ALL DEPENDS "${_ps4_stamp}")
    endif()
endif()
set_target_properties(d3_platform PROPERTIES CXX_STANDARD 17)
# Mods of the platform layer. As with the game's mods (cmake/DecompSources.cmake), each
# D3_MOD_* option is only its setting's starting value; the game's Mods menu changes it.
# D3_MOD_FPS=1 (setting fps) shows a frame-rate counter in the window's corner
# (src/gfx/metal/nvn_metal.mm); D3_FPS=1 or 0 when starting the game shows or hides it.
set(D3_MOD_FPS "" CACHE STRING "Mod: frame-rate counter; 1 to turn on, empty for off")
# D3_MOD_FPS_CAP=N (setting fps_cap) paces presenting at N frames a second instead of the
# Switch's 60 (src/gfx/null/nvn_null.cpp); 0 leaves only the game's own limit of 150.
# D3_FPS_CAP=N when starting the game overrides it.
set(D3_MOD_FPS_CAP "" CACHE STRING "Mod: frame-rate cap; empty for the Switch's 60, 0 for none")
if(D3_MOD_FPS_CAP AND NOT D3_MOD_FPS_CAP MATCHES "^[0-9]+$")
    message(FATAL_ERROR "D3_MOD_FPS_CAP must be a number")
endif()
# D3_MOD_LAN (setting lan, at the next start; on unless set empty or 0) carries the game's
# local wireless play (Network Settings > Local Communication) between copies of the game on
# one LAN or VPN (src/nn/ldn/ldn.cpp, docs/LAN-COOP.md); off, local wireless stays
# unavailable as before. D3_LDN_PEERS names hosts a scan cannot reach by broadcast.
set(D3_MOD_LAN "1" CACHE STRING "LAN play through Local Communication; 1 for on (the default), empty or 0 for off")
# Local co-op tells Switch builds and PS4-only builds apart (they number the game's data
# differently and cannot play together).
if(D3_NO_SWITCH)
    target_compile_definitions(d3_platform PRIVATE D3_NO_SWITCH=1)
endif()
# D3_MOD_VSYNC=1 (setting vsync) presents in step with the display (src/gfx/metal/nvn_metal.mm),
# which then paces the game at its refresh rate; D3_VSYNC=1 or 0 when starting the game
# overrides it.
set(D3_MOD_VSYNC "" CACHE STRING "Mod: vsync; 1 to turn on, empty for off")
# D3_MOD_GRAPHICS (set in cmake/DecompSources.cmake): the choices the renderer draws:
#   Anisotropic    16x anisotropic filtering, so slanted textures such as the floor stay sharp;
#   TextureDetail  textures use a sharper mip level (a bias of -0.5);
#   Sharpen        a sharpening filter on the finished picture.
# The first two apply at the next start, Sharpen at once.

if(D3_DEDICATED_PROBE)
    # No LAN, even if the normal default or the build cache enables it.
    set(D3_MOD_LAN "")
endif()

# The mods' settings start from the D3_MOD_* options' values (src/host/mod_settings.cpp);
# the game's Mods menu changes them from there, in <save>/mods.txt.
set(_mod_defaults "")
foreach(_name RUN_SPEED RENDER_SIZE FILTERS GRAPHICS CAMERA_DISTANCE CHASE_CAMERA SEASON
        CONTROLLER_ICONS CHEATS LOAD_WORLD BLIZZCON DEV_TOOLS MOUSE VENDOR EXCLUSIVES PVP CORRUPT
        EVENTS WORLD_BOSS_MINUTES THEME CHALLENGE QOL ANCIENTS ITEM_LEVEL LOOT FPS FPS_CAP LAN VSYNC)
    string(TOLOWER "${_name}" _key)
    set(_value "${D3_MOD_${_name}}")
    string(REPLACE "\\" "\\\\" _value "${_value}")
    string(REPLACE "\"" "\\\"" _value "${_value}")
    string(APPEND _mod_defaults "    {\"${_key}\", \"${_value}\"},\n")
endforeach()
file(WRITE "${CMAKE_BINARY_DIR}/generated/mod_defaults.inc.new" "${_mod_defaults}")
configure_file("${CMAKE_BINARY_DIR}/generated/mod_defaults.inc.new" "${CMAKE_BINARY_DIR}/generated/mod_defaults.inc" COPYONLY)
set_property(SOURCE src/host/mod_settings.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}/generated")

# Data that exists in the original program but that the decomp does not define yet,
# written out as C from the player's own dump. The output is game content and stays
# in the build directory.
set(D3_EXTRACTED "${CMAKE_BINARY_DIR}/generated/extracted_data.c")
# 2.7.7 has no debug file: symbol names and addresses from the decomp's data/2.7.7
# folder, and data sizes from the 2.6.2 debug file (your cartridge dump in game/) where known.
set(D3_SYMBOLS_CSV "${D3_DECOMP_ROOT}/data/2.7.7" CACHE PATH "Decomp data/<version> folder to use instead of the dump's debug file")
set(D3_SIZE_HINTS "${PROJECT_SOURCE_DIR}/game/romfs/DiabloIIINX64r.nss" CACHE FILEPATH "The 2.6.2 DiabloIIINX64r.nss, for data sizes")
set(_extract_args)
if(D3_SYMBOLS_CSV)
    list(APPEND _extract_args --symbols-csv "${D3_SYMBOLS_CSV}")
    if(D3_SIZE_HINTS)
        list(APPEND _extract_args --size-hints "${D3_SIZE_HINTS}")
    endif()
endif()
if(D3_NO_SWITCH)
    if(D3_SIZE_HINTS)
        message(FATAL_ERROR "D3_NO_SWITCH requires -DD3_SIZE_HINTS=")
    endif()
    if(EXISTS "${D3_GAME_DIR}/exefs/main" OR EXISTS "${D3_GAME_DIR}/romfs/DiabloIIINX64r.nss")
        message(FATAL_ERROR "D3_NO_SWITCH requires a private game root without Switch inputs")
    endif()
elseif(EXISTS "${D3_GAME_DIR}/exefs/main" AND (D3_SYMBOLS_CSV OR EXISTS "${D3_GAME_DIR}/romfs/DiabloIIINX64r.nss"))
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_custom_command(OUTPUT "${D3_EXTRACTED}"
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/extract_data.py"
                --game "${D3_GAME_DIR}" --out "${D3_EXTRACTED}" ${_extract_args}
                --skip-defined-in "${CMAKE_BINARY_DIR}/decomp_objects.txt"
        DEPENDS tools/extract_data.py config/extract_symbols.txt "${D3_GAME_DIR}/exefs/main"
                $<TARGET_OBJECTS:d3_decomp>
        COMMENT "Extracting data definitions from the game dump")
    # The objects of this build exactly: the object directory can also hold leftovers
    # from source files the decomp has since removed.
    file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/decomp_objects.txt" CONTENT "$<JOIN:$<TARGET_OBJECTS:d3_decomp>,\n>\n")
    add_library(d3_extracted OBJECT "${D3_EXTRACTED}")
    target_compile_options(d3_extracted PRIVATE -w)
else()
    message(STATUS "No game dump in ${D3_GAME_DIR}: extracted data definitions are not built")
endif()

# PCM banks do not use these FMOD Vorbis headers. Ogg streams have their own headers.
if(D3_NO_SWITCH OR D3_PCM_BANKS)
    add_library(d3_vorbis_setups OBJECT src/audio/vorbis_setups_pcm.c)
elseif(TARGET d3_extracted)
    set(D3_VORBIS_SETUPS "${CMAKE_BINARY_DIR}/generated/vorbis_setups.c")
    add_custom_command(OUTPUT "${D3_VORBIS_SETUPS}"
        COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/extract_vorbis_setups.py"
                "${D3_GAME_DIR}/exefs/main" "${D3_VORBIS_SETUPS}"
        DEPENDS tools/extract_vorbis_setups.py tools/extract_data.py "${D3_GAME_DIR}/exefs/main"
        COMMENT "Extracting Vorbis setup packets from the game dump")
    add_library(d3_vorbis_setups OBJECT "${D3_VORBIS_SETUPS}")
endif()

# Gap-fillers written against the decomp's own headers (src/replace/README.md).
file(GLOB D3_REPLACE_SOURCES CONFIGURE_DEPENDS src/replace/*.cc src/replace/*.cpp)
add_library(d3_replace OBJECT ${D3_REPLACE_SOURCES})
target_link_libraries(d3_replace PRIVATE d3_decomp_flags)
set_source_files_properties(src/replace/protobuf_field_skipper.cc PROPERTIES COMPILE_OPTIONS -funsigned-char)   # protobuf's setting

# Sound: the FMOD functions (src/audio/fmod_host.cpp) with a private copy of the
# decomp's Ogg Vorbis decoder, whose memory comes from the host and not from the
# game's heap (src/audio/ogg_alloc.c). The pieces are joined into one object in
# which everything but the FMOD functions is local, so the copy does not collide
# with the one the game itself links for its videos.
set(_d3_ogg "${D3_DECOMP_ROOT}/src/Contrib/Contrib/OggVorbis")
file(GLOB D3_SOUND_VORBIS CONFIGURE_DEPENDS "${_d3_ogg}/libogg/src/*.c" "${_d3_ogg}/libvorbis/lib/*.c")
add_library(d3_sound OBJECT src/audio/fmod_host.cpp src/audio/sound_effects.cpp src/audio/ogg_alloc.c ${D3_SOUND_VORBIS})
target_link_libraries(d3_sound PRIVATE d3_decomp_flags)
target_compile_options(d3_sound PRIVATE -fvisibility=hidden -w)
set_source_files_properties(${D3_SOUND_VORBIS} PROPERTIES COMPILE_OPTIONS "-std=gnu89;-funsigned-char;-ffast-math")   # as in cmake/DecompSources.cmake
target_include_directories(d3_sound PRIVATE "${_d3_ogg}/libogg/include" "${_d3_ogg}/libvorbis/include" "${_d3_ogg}/libvorbis/lib")
set(D3_SOUND_OBJECT "${CMAKE_BINARY_DIR}/generated/sound.o")
# Apple's ld -r makes the hidden symbols local by itself. GNU ld keeps them global (but
# hidden), and Windows objects have no hidden symbols at all; either way they would
# collide with the game's own Vorbis. So objcopy makes everything local except the
# FMOD functions and the d3_ hooks the rest of the program calls.
set(_d3_sound_localize)
if(NOT APPLE)
    get_filename_component(_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
    find_program(D3_OBJCOPY NAMES llvm-objcopy objcopy HINTS "${_cc_dir}" REQUIRED)
    set(_d3_sound_localize COMMAND "${D3_OBJCOPY}" --wildcard "--keep-global-symbol=FMOD_*"
        "--keep-global-symbol=d3_*" "${D3_SOUND_OBJECT}")
endif()
if(WIN32)
    # Windows' linker cannot join objects (-r). The sound objects' own symbols are renamed
    # instead (tools/sound_archive.py) and linked from an archive.
    find_program(D3_NM NAMES llvm-nm nm HINTS "${_cc_dir}" REQUIRED)
    set(D3_SOUND_ARCHIVE "${CMAKE_BINARY_DIR}/generated/sound.a")
    add_custom_command(OUTPUT "${D3_SOUND_ARCHIVE}"
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/sound_archive.py" --objcopy "${D3_OBJCOPY}"
            --nm "${D3_NM}" --ar "${CMAKE_AR}" --out "${D3_SOUND_ARCHIVE}" $<TARGET_OBJECTS:d3_sound>
        DEPENDS d3_sound $<TARGET_OBJECTS:d3_sound> tools/sound_archive.py
        COMMAND_EXPAND_LISTS
        COMMENT "Archiving the sound code with its Vorbis decoder kept private")
    add_custom_target(d3_sound_archive DEPENDS "${D3_SOUND_ARCHIVE}")
    set(D3_SOUND_OBJECT "")
else()
add_custom_command(OUTPUT "${D3_SOUND_OBJECT}"
    COMMAND "${CMAKE_C_COMPILER}" -r -nostdlib -o "${D3_SOUND_OBJECT}" $<TARGET_OBJECTS:d3_sound>
    ${_d3_sound_localize}
    DEPENDS d3_sound $<TARGET_OBJECTS:d3_sound>
    COMMAND_EXPAND_LISTS
    COMMENT "Joining the sound code and its Vorbis decoder")
set_source_files_properties("${D3_SOUND_OBJECT}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
endif()

# No game assets or audio hardware: exercise the same backend with synthetic banks.
if(APPLE AND (D3_NO_SWITCH OR D3_PCM_BANKS))
    add_executable(d3_pcm_probe EXCLUDE_FROM_ALL tools/test_desktop_pcm.cpp
        $<TARGET_OBJECTS:d3_sound> $<TARGET_OBJECTS:d3_vorbis_setups>)
    target_include_directories(d3_pcm_probe PRIVATE "${D3_DECOMP_ROOT}/src")
endif()

# The program: host entry point + game + middleware + platform layer + gap-fillers
# + the selected data profile. Without a profile, only the data check is defined.
add_executable(d3_check src/host/main.cpp)
target_compile_definitions(d3_check PRIVATE D3_DEFAULT_GAME_DIR="${D3_GAME_DIR}")
if(WIN32)
    target_link_options(d3_check PRIVATE -static)
elseif(NOT APPLE)
    # Compiled against the private libc++'s headers (above), so link that library too;
    # on macOS the system's C++ library is libc++ already.
    target_link_options(d3_check PRIVATE -nostdlib++)
    target_link_libraries(d3_check PRIVATE "${D3_LIBCXX_LIB}/libc++.a" "${D3_LIBCXX_LIB}/libc++abi.a" pthread)
endif()
if(D3_NO_SWITCH OR TARGET d3_extracted)
    set(_data_objects "")
    if(TARGET d3_extracted)
        set(_data_objects $<TARGET_OBJECTS:d3_extracted>)
    endif()
    # The platform layer is linked first so that its start-up code (the crash
    # reporter) runs before the game's static initialisers.
    add_executable(d3 $<TARGET_OBJECTS:d3_platform> src/host/main.cpp
        $<TARGET_OBJECTS:d3_decomp>
        $<TARGET_OBJECTS:d3_replace> ${_data_objects} $<TARGET_OBJECTS:d3_vorbis_setups> "${D3_SOUND_OBJECT}")
    target_compile_definitions(d3 PRIVATE D3_DEFAULT_GAME_DIR="${D3_GAME_DIR}" D3_WITH_GAME)
    if(D3_DEDICATED_PROBE)
        target_compile_definitions(d3 PRIVATE D3_DEDICATED_PROBE=1)
    endif()
    if(D3_HEADLESS_HOST)
        target_compile_definitions(d3 PRIVATE D3_HEADLESS_HOST=1)
    endif()
    if(D3_NO_SWITCH)
        target_compile_definitions(d3 PRIVATE D3_NO_SWITCH=1 D3_DEFAULT_SAVE_DIR="${D3_SAVE_DIR}"
            D3_DEFAULT_SNO_DIR="${D3_DESKTOP_PACK_DIR}")
    endif()
    # Link the private C++ library and export nothing but main, so that no C++ symbol
    # of this program is shared with the system's libraries (see D3_LIBCXX_ROOT above).
    if(NOT WIN32)
        target_link_libraries(d3 PRIVATE "${D3_LIBCXX_LIB}/libc++.a" "${D3_LIBCXX_LIB}/libc++abi.a")
    endif()
    if(WIN32)
        # libc++, libunwind and winpthreads linked in, so the .exe needs only SDL2.dll
        # beside it. A Windows program exports nothing unless asked.
        target_link_options(d3 PRIVATE -static)
        add_dependencies(d3 d3_sound_archive)
        target_link_libraries(d3 PRIVATE "${D3_SOUND_ARCHIVE}" SDL2::SDL2 pthread ws2_32 bcrypt)
        target_link_options(d3 PRIVATE -Wl,--error-limit=0)
        add_custom_command(TARGET d3 POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:d3>)
        if(D3_HEADLESS_HOST)
            # A console program, so Ctrl-C and closing its window reach it (and it closes the
            # router's ports first). Last on the line, after SDL2's -mwindows.
            target_link_libraries(d3 PRIVATE -Wl,--subsystem,console)
        endif()
    elseif(APPLE)
        target_link_options(d3 PRIVATE -nostdlib++ "-Wl,-exported_symbol,_main")
        target_link_libraries(d3 PRIVATE SDL2::SDL2 "-framework Metal" "-framework QuartzCore" "-framework Foundation" "-framework AppKit"
            "-framework ImageIO" "-framework CoreGraphics" "-framework MetalFX")
    else()
        # An ELF program exports nothing unless asked; keep libc++'s symbols out of the
        # dynamic table so the system's libraries never bind to them.
        target_link_options(d3 PRIVATE -nostdlib++ "-Wl,--exclude-libs,ALL"
            "-Wl,--version-script=${PROJECT_SOURCE_DIR}/cmake/linux_exports.map")
        set_property(TARGET d3 APPEND PROPERTY LINK_DEPENDS "${PROJECT_SOURCE_DIR}/cmake/linux_exports.map")
        target_link_libraries(d3 PRIVATE SDL2::SDL2 pthread dl m)
    endif()
    set_target_properties(d3_decomp PROPERTIES EXCLUDE_FROM_ALL OFF)
endif()
