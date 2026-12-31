# pes2009 - Pro Evolution Soccer 2009 (Xbox 360, Europe) on ReXGlue. SDK boilerplate lives in generated/rexglue.cmake.
# Public (offline) build. The ReGPU plugin (rexgpu-regpu.dll, Direct3D 12) is built from .\regpu by tools\windows\build_regpu.ps1.

cmake_minimum_required(VERSION 3.25)
project(pes2009 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(generated/rexglue.cmake)

# vpkd3d128 FLOAT16 sign fix: the build re-runs codegen, so the generated code is fixed after every codegen run, before it
# compiles. Writes only files that still need it. tools/windows/fix_vpkd3d.ps1.
if(WIN32)
    add_custom_command(TARGET pes2009_codegen POST_BUILD
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tools/windows/fix_vpkd3d.ps1"
        VERBATIM)
endif()

set(PES2009_SOURCES
    src/main.cpp
    src/pes2009_usbcam.cpp
    src/offline/offline_setup.cpp
)
if(WIN32)
    list(APPEND PES2009_SOURCES src/pes2009_input_lock.cpp src/update/nobk_update.cpp)
endif()

if(WIN32)
    # The exe's icon: steam/icon.ico when it exists (your own; not in the repository)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/steam/icon.ico")
        enable_language(RC)
        set(PES2009_ICON_RC "${CMAKE_CURRENT_BINARY_DIR}/pes2009_icon.rc")
        file(WRITE "${PES2009_ICON_RC}.tmp" "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/steam/icon.ico\"\n")
        file(COPY_FILE "${PES2009_ICON_RC}.tmp" "${PES2009_ICON_RC}" ONLY_IF_DIFFERENT)
        list(APPEND PES2009_SOURCES "${PES2009_ICON_RC}")
    endif()
    add_executable(pes2009 WIN32 ${PES2009_SOURCES})
else()
    add_executable(pes2009 ${PES2009_SOURCES})
endif()

rexglue_setup_target(pes2009)

if(WIN32)
    target_link_libraries(pes2009 PRIVATE ole32 uuid bcrypt winhttp)
    # Updates (src/update): the public half of the signing keys, one per line. Without the file the game has no updates.
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/update_public_key.txt" PES2009_KEYS REGEX "^[0-9a-f]+$")
    string(REPLACE ";" "" PES2009_KEYS "${PES2009_KEYS}")
    target_compile_definitions(pes2009 PRIVATE NOBK_UPDATE_KEY="${PES2009_KEYS}")
endif()
