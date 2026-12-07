# The overlay menu (src/host/overlay.cpp, overlay_menu.cpp): our own menu drawn with Dear ImGui
# (MIT), on desktops with a renderer: Vulkan (Windows, Linux) or Metal (macOS). Its source is the
# release's toolchain/imgui (tools/release/make_release.py; D3_IMGUI_DIR), or downloaded at
# configure time, file by file, at a fixed version and checked against the hashes below.
# Phones, tablets and the headless builds have no overlay (src/host/overlay_stub.cpp).
set(D3_IMGUI_VERSION "v1.93.1")
set(_d3_imgui_files
    "imconfig.h fa91f606da783669ffd485f3f9e0cd0d92cddeac459efce4c2b9327cce7a3233"
    "imgui.h 0c3429ce2ed7a6768c36c03dcae7cac64b4ec76a3fcdfacf804e8f5ae2bec423"
    "imgui_internal.h 83f5a016a7bfaf4352bcba31bc18fac6cf07027aeaf2c5e13258de519158a00a"
    "imgui.cpp fbfc418629d5e86a9df96aa8dba9a98cd19361d3eb8bce08f5f783b1217c60fe"
    "imgui_draw.cpp ddf314f4c712b3cde04d717271d537673b7d1410ff0fb9964deea046aac7c9bb"
    "imgui_tables.cpp 21dee187d607398542836721836271ddd94622a49318a272f278caa85db92634"
    "imgui_widgets.cpp e6b16f4bfaa4c50337d22c20435bed2da52df506429b4223d48c7a1e92277982"
    "imstb_rectpack.h c2fd035bb5579aaaaf8481501ade939020234426474717c02841729b43fa88ff"
    "imstb_textedit.h 1596ceb3f28e83dbfe690e4bf525e2a77abde8002fae2eb15508c37a8583fca7"
    "imstb_truetype.h e5d9abe6e4b99ac827d4830330014d766d0cdd85c5b206284a9920ebe7132f8f"
    "LICENSE.txt 173506a2d6f7fb67990d257fb2507f188690eca39060c39469ae7bef43aae2a3"
    "backends/imgui_impl_vulkan.h b6bb04b3457afaea64cc0f09b902aad32cbeada0e846bec9f05efbf66329f9f9"
    "backends/imgui_impl_vulkan.cpp e185bc743838bacece2478e5287390f49763466692cf095a3afc54acb689d439"
    "backends/imgui_impl_metal.h 76dccde7cb59b39e697e0ba850ca27f2df036bf758cd5717274e4264407bbb04"
    "backends/imgui_impl_metal.mm 4c6d28f7091b9ef23bfb28c69ec11dd42d6979bc0508dbe364faafe99f4fe633")

set(_d3_overlay_renderer "")
if(NOT ANDROID AND NOT IOS AND NOT D3_DEDICATED_PROBE AND NOT D3_HEADLESS_HOST)
    if(APPLE AND NOT D3_MAC_VULKAN)
        set(_d3_overlay_renderer metal)
    elseif(D3_VULKAN_INCLUDE)
        set(_d3_overlay_renderer vulkan)
    endif()
endif()
if(_d3_overlay_renderer)
    set(_d3_overlay_default ON)
else()
    set(_d3_overlay_default OFF)
endif()
option(D3_OVERLAY "The overlay menu (F10), drawn with Dear ImGui (downloads its source)" ${_d3_overlay_default})
set(D3_IMGUI_DIR "" CACHE PATH "Dear ImGui's source (the folder holding imgui.h); empty: downloaded")

if(D3_OVERLAY AND _d3_overlay_renderer)
    set(_imgui "${D3_IMGUI_DIR}")
    if(NOT _imgui)
        set(_imgui "${CMAKE_BINARY_DIR}/generated/imgui-${D3_IMGUI_VERSION}")
        foreach(_entry ${_d3_imgui_files})
            separate_arguments(_pair UNIX_COMMAND "${_entry}")
            list(GET _pair 0 _file)
            list(GET _pair 1 _sha)
            if(EXISTS "${_imgui}/${_file}")
                file(SHA256 "${_imgui}/${_file}" _have)
                if(_have STREQUAL _sha)
                    continue()
                endif()
            endif()
            file(DOWNLOAD "https://raw.githubusercontent.com/ocornut/imgui/${D3_IMGUI_VERSION}/${_file}" "${_imgui}/${_file}"
                EXPECTED_HASH SHA256=${_sha} STATUS _imgui_status)
            list(GET _imgui_status 0 _imgui_code)
            if(NOT _imgui_code EQUAL 0)
                message(FATAL_ERROR "Could not download Dear ImGui's ${_file} (${_imgui_status}); set D3_IMGUI_DIR to its source, "
                                    "or configure with -DD3_OVERLAY=OFF")
            endif()
        endforeach()
    endif()
    if(NOT EXISTS "${_imgui}/imgui.h")
        message(FATAL_ERROR "No Dear ImGui source in ${_imgui} (it needs imgui.h)")
    endif()
    set(_imgui_sources "${_imgui}/imgui.cpp" "${_imgui}/imgui_draw.cpp" "${_imgui}/imgui_tables.cpp" "${_imgui}/imgui_widgets.cpp")
    if(_d3_overlay_renderer STREQUAL "metal")
        list(APPEND _imgui_sources "${_imgui}/backends/imgui_impl_metal.mm")
        set_source_files_properties("${_imgui}/backends/imgui_impl_metal.mm" PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    else()
        list(APPEND _imgui_sources "${_imgui}/backends/imgui_impl_vulkan.cpp")
        # The renderer loads Vulkan through SDL, so the backend gets its functions the same way.
        set_source_files_properties("${_imgui}/backends/imgui_impl_vulkan.cpp" PROPERTIES
            COMPILE_DEFINITIONS IMGUI_IMPL_VULKAN_NO_PROTOTYPES INCLUDE_DIRECTORIES "${D3_VULKAN_INCLUDE}")
    endif()
    target_sources(d3_platform PRIVATE ${_imgui_sources} src/host/overlay.cpp src/host/overlay_menu.cpp)
    target_include_directories(d3_platform PRIVATE "${_imgui}" "${_imgui}/backends")
    # IMGUI_DISABLE_TIME_FUNCTIONS: ImGui defines its own localtime_r on Windows, which src/compat/win32/d3_posix.h
    # already has; it only stamps debug logs with it.
    target_compile_definitions(d3_platform PRIVATE D3_OVERLAY IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEMO_WINDOWS
        IMGUI_DISABLE_TIME_FUNCTIONS)
    message(STATUS "Overlay menu: Dear ImGui ${D3_IMGUI_VERSION} (${_d3_overlay_renderer}, from ${_imgui})")
else()
    target_sources(d3_platform PRIVATE src/host/overlay_stub.cpp)
    message(STATUS "Overlay menu: none")
endif()
