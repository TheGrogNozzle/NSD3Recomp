# Desktop builds consume a prebuilt PS4-only pack and never invoke the legacy
# build-time packer (or its --remove path) against the player's loose files.
set(D3_SNO_DIR "" CACHE PATH "Prebuilt PS4-only loose pack for D3_NO_SWITCH")
set(D3_DESKTOP_PACK_DIR "")

function(d3_require_desktop_pack pack)
    set(manifest "${pack}/ps4pack.txt")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/check_desktop_pack.py" "${manifest}"
        RESULT_VARIABLE result)
    if(result STREQUAL "0")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
        return()
    endif()
    message(FATAL_ERROR "D3_NO_SWITCH requires a prebuilt PS4 pack marked '#pack<TAB>no-switch': ${manifest}")
endfunction()

if(D3_SNO_DIR)
    set(D3_DESKTOP_PACK_DIR "${D3_SNO_DIR}")
elseif(NOT "$ENV{D3_SNO_DIR}" STREQUAL "")
    set(D3_DESKTOP_PACK_DIR "$ENV{D3_SNO_DIR}")
elseif(D3_PS4_PACK OR EXISTS "${D3_SAVE_DIR}/loose")
    set(D3_DESKTOP_PACK_DIR "${D3_SAVE_DIR}/loose")
endif()
if(D3_DESKTOP_PACK_DIR)
    get_filename_component(D3_DESKTOP_PACK_DIR "${D3_DESKTOP_PACK_DIR}" ABSOLUTE)
    d3_require_desktop_pack("${D3_DESKTOP_PACK_DIR}")
    if(NOT D3_MOD_LOOSE_FILES)
        message(FATAL_ERROR "A desktop PS4 pack requires -DD3_MOD_LOOSE_FILES=1")
    endif()
endif()
if(D3_SNO_DIR AND NOT "$ENV{D3_SNO_DIR}" STREQUAL "")
    # Runtime overrides the compiled default. Catch invalid overrides already
    # present during configure too.
    d3_require_desktop_pack("$ENV{D3_SNO_DIR}")
endif()
