cmake_minimum_required(VERSION 3.24)
file(READ "${CMAKE_CURRENT_LIST_DIR}/VERSION" STONEKEEP_VERSION)
string(STRIP "${STONEKEEP_VERSION}" STONEKEEP_VERSION)
project(stonekeep_recompiled VERSION ${STONEKEEP_VERSION} LANGUAGES C CXX)
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(STONEKEEP_BUILD_GAME "Build stonekeep.exe, the game with its launcher" ON)
option(STONEKEEP_BUILD_TESTS "Build the headless tests" ON)

set(PCRECOMP "${CMAKE_SOURCE_DIR}/third_party/pcrecomp" CACHE PATH "Vendored pcrecomp checkout")
set(STONEKEEP_RECOMP_DIR "${CMAKE_SOURCE_DIR}/src/recomp/gen" CACHE PATH "Generated recompilation")

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

find_package(Threads REQUIRED)

if(NOT WIN32)
    # The recompiled code chains its blocks with [[clang::musttail]]; GCC cannot guarantee those tail calls.
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "Linux builds need clang: configure with -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++")
    endif()
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
else()
    # FluidSynth's __FILE__ strings would otherwise carry the build machine's path into the shipped DLL.
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=>")
endif()

# clang rewrites `mov ax, [eax]` of the recompiled code into a movzx that drops the upper bits (tests/codegen_tests.c).
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT MSVC)
    add_compile_options("SHELL:-mllvm -fixup-byte-word-insts=false")
endif()

file(READ "${CMAKE_SOURCE_DIR}/config/game_versions.ini" GAME_VERSIONS_TEXT)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/config/game_versions.ini")
configure_file("${CMAKE_SOURCE_DIR}/src/core/game_versions_data.h.in"
               "${CMAKE_BINARY_DIR}/generated/core/game_versions_data.h" @ONLY)
configure_file("${CMAKE_SOURCE_DIR}/src/core/version.h.in"
               "${CMAKE_BINARY_DIR}/generated/core/version.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")
set_source_files_properties(src/stonekeep.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/generated/core/version.h")

if(MSVC)
    set(STONEKEEP_WARNINGS /W4 /permissive- /utf-8)
else()
    set(STONEKEEP_WARNINGS -Wall -Wextra)
endif()

file(GLOB STONEKEEP_TRANSLATIONS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/translations/*.txt")
list(SORT STONEKEEP_TRANSLATIONS)
set(STONEKEEP_TRANSLATION_LIST "${CMAKE_BINARY_DIR}/generated/translations.txt")
file(CONFIGURE OUTPUT "${STONEKEEP_TRANSLATION_LIST}" CONTENT "${STONEKEEP_TRANSLATIONS}")
set(STONEKEEP_TRANSLATION_SOURCE "${CMAKE_BINARY_DIR}/generated/translation_data.cpp")
add_custom_command(OUTPUT "${STONEKEEP_TRANSLATION_SOURCE}"
    COMMAND ${CMAKE_COMMAND} -DINPUT_LIST=${STONEKEEP_TRANSLATION_LIST} -DOUTPUT=${STONEKEEP_TRANSLATION_SOURCE}
            -DSYMBOL=kTranslationFiles -DNORMALIZE_EOL=ON -P "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
    DEPENDS "${STONEKEEP_TRANSLATION_LIST}" ${STONEKEEP_TRANSLATIONS} "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
    COMMENT "Embedding the translated text")

add_library(stonekeep_lzma STATIC third_party/lzma/LzmaDec.c third_party/lzma/Lzma2Dec.c)
target_include_directories(stonekeep_lzma SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/third_party/lzma")
if(MSVC)
    target_compile_options(stonekeep_lzma PRIVATE /w)
else()
    target_compile_options(stonekeep_lzma PRIVATE -w)
endif()

add_library(stonekeep_core STATIC
    "${STONEKEEP_TRANSLATION_SOURCE}"
    src/common/sk_l10n.c
    src/core/cd_install.cpp
    src/core/crash_report.c
    src/core/disc_image.cpp
    src/core/discovery.cpp
    src/core/edition_diagnostics.cpp
    src/core/file_lock.cpp
    src/core/import_media.cpp
    src/core/game_config.cpp
    src/core/game_version.cpp
    src/core/inflate.cpp
    src/core/ini.cpp
    src/core/inno_setup.cpp
    src/core/install.cpp
    src/core/instance.cpp
    src/core/log.cpp
    src/core/official_patch.cpp
    src/core/paths.cpp
    src/core/process.cpp
    src/core/save_guard.cpp
    src/core/save_vfs.cpp
    src/core/save_preview.cpp
    src/core/script_fixes.cpp
    src/core/settings.cpp
    src/core/sha256.cpp
    src/core/source_files.cpp
    src/core/storage_diagnostics.cpp
    src/core/text_language.cpp
    src/core/game_text.cpp
    src/core/book_slots.cpp
    src/core/french_text.cpp
    src/core/german_text.cpp
    src/core/ui_text.cpp
    src/core/video_text.cpp
    src/core/zip_reader.cpp)
target_include_directories(stonekeep_core PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_BINARY_DIR}/generated")
target_include_directories(stonekeep_core PRIVATE "${CMAKE_SOURCE_DIR}/src/launcher")
target_compile_definitions(stonekeep_core PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(stonekeep_core PRIVATE stonekeep_lzma)
if(WIN32)
    target_link_libraries(stonekeep_core PUBLIC shell32 ole32)
else()
    target_link_libraries(stonekeep_core PUBLIC Threads::Threads)
endif()
target_compile_options(stonekeep_core PRIVATE ${STONEKEEP_WARNINGS})

find_package(SDL3 CONFIG REQUIRED)

# Shared by the game, the launcher and the tests: display arithmetic, the monitors, the graphics cards and the pad's
# bindings (Trespasser's jpt_display, jpt_monitors and jpt_gpu). Windows asks DXGI and Win32; Linux asks Vulkan and SDL.
add_library(stonekeep_common STATIC
    src/common/sk_display.c
    src/common/sk_gpu_labels.c
    src/runtime/dialogue_skip.c
    src/runtime/floor_entry.c
    src/runtime/gamepad.c
    src/runtime/present/sdl_keys.c)
target_include_directories(stonekeep_common PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_compile_definitions(stonekeep_common PRIVATE _CRT_SECURE_NO_WARNINGS)
target_compile_options(stonekeep_common PRIVATE ${STONEKEEP_WARNINGS})
if(WIN32)
    target_sources(stonekeep_common PRIVATE src/common/sk_gpu.c src/common/sk_monitors.c)
    target_link_libraries(stonekeep_common PUBLIC user32 d3d11 dxgi dxguid)
else()
    find_path(STONEKEEP_VULKAN_INCLUDE vulkan/vulkan.h REQUIRED)
    target_sources(stonekeep_common PRIVATE src/common/sk_gpu_vulkan.c src/common/sk_monitors_sdl.c)
    target_include_directories(stonekeep_common PRIVATE "${STONEKEEP_VULKAN_INCLUDE}")
    target_link_libraries(stonekeep_common PUBLIC SDL3::SDL3 Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

add_library(stonekeep_imgui_core STATIC
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp)
target_include_directories(stonekeep_imgui_core PUBLIC
    "${CMAKE_SOURCE_DIR}/third_party/imgui"
    "${CMAKE_SOURCE_DIR}/third_party/imgui/backends")
target_compile_definitions(stonekeep_imgui_core PRIVATE _CRT_SECURE_NO_WARNINGS)

# The game's presenter (pcrecomp's runtime/present, without its Win32 menu) and its Dear ImGui overlay on the same
# device (Trespasser's debug_menu_panel): Direct3D 11 on Windows, SDL GPU (Vulkan) on Linux.
add_library(stonekeep_present STATIC
    src/runtime/present/present.c
    src/runtime/present/pointer_follow.c
    src/runtime/present/present_scene.c
    src/runtime/gfx_scene.c
    src/runtime/sprite_decode.c
    src/runtime/fps_counter.c
    src/runtime/hotkeys.c
    src/runtime/menu_layout.c
    src/runtime/menu_hd.cpp
    src/runtime/compass_policy.c
    src/runtime/journal_state.c
    src/runtime/guest_format.c
    src/runtime/minimap.c
    src/runtime/navigation.c
    src/runtime/enemy_health.c
    src/runtime/route.c
    src/runtime/door_policy.c
    src/runtime/waypoint.c
    src/runtime/gates.c
    src/runtime/objective_policy.c
    src/runtime/objectives.c
    src/runtime/inventory.c
    src/runtime/item_picture.c
    src/runtime/item_outline.c
    src/runtime/overlay_panel.cpp
    src/runtime/settings_menu.c)
target_include_directories(stonekeep_present PUBLIC "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime")
target_compile_definitions(stonekeep_present PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(stonekeep_present PUBLIC stonekeep_common stonekeep_imgui_core)
if(WIN32)
    target_sources(stonekeep_present PRIVATE
        src/runtime/present/present_d3d.c
        src/runtime/present/present_pad.c
        src/runtime/present/present_pad_sdl.c
        src/runtime/present/present_video.c
        src/runtime/present/present_win.c
        src/runtime/present/scene_gpu_d3d11.c
        third_party/imgui/backends/imgui_impl_dx11.cpp)
    target_link_libraries(stonekeep_present PUBLIC user32 gdi32 d3d11 dxgi dxguid d3dcompiler SDL3::SDL3)
    set(STONEKEEP_PRESENT_BACKEND
        src/runtime/present/present_d3d.c src/runtime/present/present_pad.c src/runtime/present/present_pad_sdl.c
        src/runtime/present/present_video.c
        src/runtime/present/present_win.c src/runtime/present/scene_gpu_d3d11.c)
else()
    # GLSL ports of the HLSL passes, compiled to SPIR-V and embedded as C arrays (k_<name>).
    find_program(STONEKEEP_GLSLANG glslangValidator REQUIRED)
    set(STONEKEEP_SHADER_DIR "${CMAKE_SOURCE_DIR}/src/runtime/present/shaders")
    set(STONEKEEP_SPIRV_DIR "${CMAKE_BINARY_DIR}/generated/spirv")
    file(MAKE_DIRECTORY "${STONEKEEP_SPIRV_DIR}")
    file(GLOB STONEKEEP_SHADER_INCLUDES CONFIGURE_DEPENDS "${STONEKEEP_SHADER_DIR}/*.glsl")
    set(STONEKEEP_SPIRV_HEADERS)
    foreach(shader scene.vert scene.frag scene_enhance.frag scene_draw.frag fullscreen.vert present.frag video_convert.frag
                   video_smooth.frag video_deblock_x.frag video_deblock_y.frag video_final.frag)
        string(REPLACE "." "_" symbol "${shader}")
        set(header "${STONEKEEP_SPIRV_DIR}/${symbol}.spv.h")
        add_custom_command(OUTPUT "${header}"
            COMMAND "${STONEKEEP_GLSLANG}" -V --target-env vulkan1.0 --vn "k_${symbol}" -I"${STONEKEEP_SHADER_DIR}"
                    -o "${header}" "${STONEKEEP_SHADER_DIR}/${shader}"
            DEPENDS "${STONEKEEP_SHADER_DIR}/${shader}" ${STONEKEEP_SHADER_INCLUDES}
            COMMENT "SPIR-V ${shader}"
            VERBATIM)
        list(APPEND STONEKEEP_SPIRV_HEADERS "${header}")
    endforeach()
    add_custom_target(stonekeep_spirv DEPENDS ${STONEKEEP_SPIRV_HEADERS})
    target_sources(stonekeep_present PRIVATE
        src/runtime/present/present_pad_sdl.c
        src/runtime/present/present_sdl.c
        src/runtime/present/present_video_sdl.c
        src/runtime/present/scene_gpu_sdl.c
        third_party/imgui/backends/imgui_impl_sdlgpu3.cpp)
    target_include_directories(stonekeep_present PRIVATE "${STONEKEEP_SPIRV_DIR}" "${CMAKE_BINARY_DIR}/generated")
    add_dependencies(stonekeep_present stonekeep_spirv)
    target_link_libraries(stonekeep_present PUBLIC SDL3::SDL3 Threads::Threads m)
    set(STONEKEEP_PRESENT_BACKEND
        src/runtime/present/present_pad_sdl.c src/runtime/present/present_sdl.c src/runtime/present/present_video_sdl.c
        src/runtime/present/scene_gpu_sdl.c)
endif()
set_source_files_properties(
    src/runtime/present/present.c ${STONEKEEP_PRESENT_BACKEND} src/runtime/fps_counter.c src/runtime/hotkeys.c
    src/runtime/menu_layout.c src/runtime/menu_hd.cpp src/runtime/overlay_panel.cpp src/runtime/settings_menu.c
    src/runtime/present/present_scene.c src/runtime/gfx_scene.c src/runtime/sprite_decode.c
    src/runtime/compass_policy.c src/runtime/minimap.c src/runtime/navigation.c src/runtime/route.c src/runtime/waypoint.c
    src/runtime/enemy_health.c src/runtime/door_policy.c src/runtime/objective_policy.c src/runtime/objectives.c
    src/runtime/gates.c src/runtime/inventory.c src/runtime/item_picture.c src/runtime/item_outline.c
    PROPERTIES COMPILE_OPTIONS "${STONEKEEP_WARNINGS}")

find_package(SDL3 CONFIG REQUIRED)

# FluidSynth (LGPL-2.1+), built from the pinned source as a small DLL of its own: no GLib (its C++11 OS layer), no audio
# drivers (the mixer's SDL3 output plays what it renders), no readline, libsndfile or PortAudio. The SoundFont it plays is
# fetched by tools/fetch-soundfont.ps1 (third_party/soundfont).
include(FetchContent)
set(STONEKEEP_FLUIDSYNTH_COMMIT cd8b576ae6d33b805378356e5b33ec9f9c5b2e1b CACHE STRING "FluidSynth 2.6.3")
foreach(option alsa aufile dbus ipv6 jack ladspa libsndfile midishare network oss dsound wasapi waveout winmidi sdl3
               pulseaudio pipewire portaudio readline openmp opensles oboe coreaudio coremidi systemd)
    set(enable-${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(enable-threads ON CACHE BOOL "" FORCE)
set(osal cpp11 CACHE STRING "" FORCE)
set(BUILD_SHARED_LIBS ON)
FetchContent_Declare(fluidsynth
    GIT_REPOSITORY https://github.com/FluidSynth/fluidsynth.git
    GIT_TAG ${STONEKEEP_FLUIDSYNTH_COMMIT}
    GIT_SHALLOW FALSE
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(fluidsynth)
set(BUILD_SHARED_LIBS OFF)
foreach(fluid_target libfluidsynth libfluidsynth-OBJ)
    if(TARGET ${fluid_target})
        target_compile_options(${fluid_target} PRIVATE -w)
    endif()
endforeach()
set_target_properties(libfluidsynth PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
                                               LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Nuked-OPL3 (LGPL-2.1+), the OPL3 emulator of the Original FM music, built from the pinned source as a DLL of its own
# like FluidSynth. The pinned revision sends the chip's CHA output left and CHB right, as the hardware does.
cmake_policy(SET CMP0097 NEW)
set(STONEKEEP_NUKED_OPL3_COMMIT 267ec689abd2792469698a85bec1ebb4d57254ce CACHE STRING "Nuked-OPL3 1.8")
FetchContent_Declare(nuked_opl3
    GIT_REPOSITORY https://github.com/nukeykt/Nuked-OPL3.git
    GIT_TAG ${STONEKEEP_NUKED_OPL3_COMMIT}
    GIT_SHALLOW FALSE
    GIT_SUBMODULES ""
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(nuked_opl3)
add_library(nukedopl3 SHARED "${nuked_opl3_SOURCE_DIR}/opl3.c")
target_include_directories(nukedopl3 PUBLIC "${nuked_opl3_SOURCE_DIR}")
target_compile_options(nukedopl3 PRIVATE -w)
set_target_properties(nukedopl3 PROPERTIES PREFIX "lib" C_VISIBILITY_PRESET default WINDOWS_EXPORT_ALL_SYMBOLS ON
                                           RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
                                           LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# SDL3_mixer (zlib), static, as a memory mixer for whole speech clips: raw PCM only, so every decoder and loader is off.
set(STONEKEEP_SDL_MIXER_COMMIT 72a81869b45e249e8e67102db4e98dd2441f05a1 CACHE STRING "SDL_mixer release-3.2.4")
foreach(option AIFF WAVE VOC AU FLAC GME MOD MP3 MIDI OPUS VORBIS_STB VORBIS_VORBISFILE WAVPACK TESTS EXAMPLES INSTALL)
    set(SDLMIXER_${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(SDLMIXER_VENDORED ON CACHE BOOL "" FORCE)
set(SDLMIXER_DEPS_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_Declare(sdl_mixer
    GIT_REPOSITORY https://github.com/libsdl-org/SDL_mixer.git
    GIT_TAG ${STONEKEEP_SDL_MIXER_COMMIT}
    EXCLUDE_FROM_ALL)
set(BUILD_SHARED_LIBS OFF)
FetchContent_MakeAvailable(sdl_mixer)

# The sound: Trespasser's SDL3 output, pacer and float mixer, and the game's voice API on top of them (src/runtime/audio).
add_library(stonekeep_audio STATIC
    src/runtime/audio/audio_limiter.c
    src/runtime/audio/audio_mixer.c
    src/runtime/audio/audio_pacer.c
    src/runtime/audio/audio_policy.c
    src/runtime/audio/audio_sync.c
    src/runtime/audio/sdl_audio.c
    src/runtime/audio/sk_mixer.c
    src/runtime/audio/sk_synth.c
    src/runtime/audio/hmi_opl.c
    src/runtime/audio/sk_opl.c
    src/runtime/audio/sk_speech.c)
target_include_directories(stonekeep_audio PUBLIC "${CMAKE_SOURCE_DIR}/src/runtime")
target_link_libraries(stonekeep_audio PUBLIC SDL3::SDL3 SDL3_mixer::SDL3_mixer libfluidsynth nukedopl3)
if(NOT WIN32)
    target_link_libraries(stonekeep_audio PUBLIC Threads::Threads m)
endif()
target_compile_options(stonekeep_audio PRIVATE ${STONEKEEP_WARNINGS})

if(STONEKEEP_BUILD_GAME)
    file(GLOB STONEKEEP_GENERATED CONFIGURE_DEPENDS
        "${STONEKEEP_RECOMP_DIR}/recomp_*.c"
        "${STONEKEEP_RECOMP_DIR}/image_data.c")
    if(NOT STONEKEEP_GENERATED)
        message(FATAL_ERROR
            "No generated recompilation in ${STONEKEEP_RECOMP_DIR}. Run:\n"
            "  py -3 tools/run_lift.py --exe \"<path to SK.EXE>\"")
    endif()

    add_executable(stonekeep WIN32
        ${STONEKEEP_GENERATED}
        src/runtime/gfx_trace.c
        src/runtime/sk_audio_diag.c
        src/runtime/hmi_host.c
        src/runtime/infinite_health.c
        src/runtime/damage_multiplier.c
        src/runtime/door_unlock.c
        src/runtime/noclip.c
        src/runtime/noclip_policy.c
        src/runtime/inventory_hook.c
        src/runtime/journal_hook.c
        src/runtime/exit_text.c
        src/runtime/movie_clock.c
        src/runtime/sprite_code.c
        src/runtime/sprite_host.c
        src/runtime/host_calls.c
        src/runtime/menu_state.c
        src/runtime/text_setup.cpp
        src/runtime/midi_out.c
        src/runtime/sk_audio.c
        src/runtime/sk_levels.c
        src/runtime/sk_music.c
        src/runtime/sos_host.c
        src/runtime/main.cpp
        src/launcher/main.cpp
        "${PCRECOMP}/runtime/dos32/dos32.c")
    if(WIN32)
        target_sources(stonekeep PRIVATE src/runtime/crash_guard.c src/stonekeep.rc)
    else()
        target_sources(stonekeep PRIVATE src/runtime/crash_guard_posix.c)
    endif()
    target_include_directories(stonekeep PRIVATE
        "${CMAKE_SOURCE_DIR}/src"
        "${CMAKE_SOURCE_DIR}/src/runtime"
        "${PCRECOMP}/runtime/recomp32"
        "${PCRECOMP}/runtime/dos32")
    target_compile_definitions(stonekeep PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(stonekeep PRIVATE stonekeep_core stonekeep_present stonekeep_audio stonekeep_launcher_pages SDL3::SDL3)
    if(WIN32)
        target_link_libraries(stonekeep PRIVATE winmm shell32)
    else()
        target_link_libraries(stonekeep PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    target_include_directories(stonekeep PRIVATE "${CMAKE_SOURCE_DIR}/src/launcher" "${CMAKE_SOURCE_DIR}/third_party")

    set_source_files_properties(${STONEKEEP_GENERATED} PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    if(MSVC)
        set_source_files_properties(${STONEKEEP_GENERATED} PROPERTIES COMPILE_OPTIONS "/w")
    endif()
    set_source_files_properties(src/runtime/main.cpp src/runtime/text_setup.cpp src/launcher/main.cpp PROPERTIES COMPILE_OPTIONS "${STONEKEEP_WARNINGS}")
    if(NOT WIN32)
        set_source_files_properties(src/runtime/crash_guard_posix.c PROPERTIES COMPILE_OPTIONS "${STONEKEEP_WARNINGS}")
    endif()
endif()

if(STONEKEEP_BUILD_GAME OR STONEKEEP_BUILD_TESTS)
    file(GLOB STONEKEEP_PAGE_ICONS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/launcher/icons/*.svg")
    list(SORT STONEKEEP_PAGE_ICONS)
    list(APPEND STONEKEEP_PAGE_ICONS "${CMAKE_SOURCE_DIR}/assets/launcher/sponsor-heart.svg")
    set(STONEKEEP_PAGE_ICON_LIST "${CMAKE_BINARY_DIR}/generated/page_icons.txt")
    file(CONFIGURE OUTPUT "${STONEKEEP_PAGE_ICON_LIST}" CONTENT "${STONEKEEP_PAGE_ICONS}")
    set(STONEKEEP_PAGE_ICON_SOURCE "${CMAKE_BINARY_DIR}/generated/page_icon_data.cpp")
    add_custom_command(OUTPUT "${STONEKEEP_PAGE_ICON_SOURCE}"
        COMMAND ${CMAKE_COMMAND} -DINPUT_LIST=${STONEKEEP_PAGE_ICON_LIST} -DOUTPUT=${STONEKEEP_PAGE_ICON_SOURCE}
                -DSYMBOL=kPageIconFiles -P "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
        DEPENDS "${STONEKEEP_PAGE_ICON_LIST}" ${STONEKEEP_PAGE_ICONS} "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
        COMMENT "Embedding the page icons")

    set(STONEKEEP_HEADER_ART "${CMAKE_SOURCE_DIR}/assets/launcher/header-art.png")
    set(STONEKEEP_HEADER_ART_LIST "${CMAKE_BINARY_DIR}/generated/header_art.txt")
    file(CONFIGURE OUTPUT "${STONEKEEP_HEADER_ART_LIST}" CONTENT "${STONEKEEP_HEADER_ART}")
    set(STONEKEEP_HEADER_ART_SOURCE "${CMAKE_BINARY_DIR}/generated/header_art_data.cpp")
    add_custom_command(OUTPUT "${STONEKEEP_HEADER_ART_SOURCE}"
        COMMAND ${CMAKE_COMMAND} -DINPUT_LIST=${STONEKEEP_HEADER_ART_LIST} -DOUTPUT=${STONEKEEP_HEADER_ART_SOURCE}
                -DSYMBOL=kHeaderArtFiles -P "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
        DEPENDS "${STONEKEEP_HEADER_ART_LIST}" "${STONEKEEP_HEADER_ART}" "${CMAKE_SOURCE_DIR}/src/launcher/embed_files.cmake"
        COMMENT "Embedding the header art")

    add_library(stonekeep_imgui STATIC
        third_party/imgui/backends/imgui_impl_sdl3.cpp
        third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp)
    target_link_libraries(stonekeep_imgui PUBLIC stonekeep_imgui_core SDL3::SDL3)
    target_compile_definitions(stonekeep_imgui PRIVATE _CRT_SECURE_NO_WARNINGS)

    add_library(stonekeep_trg STATIC
        third_party/trg-launcher/src/download.cpp
        third_party/trg-launcher/src/headers.cpp
        third_party/trg-launcher/src/launcher.cpp
        third_party/trg-launcher/src/platform.cpp
        third_party/trg-launcher/src/settings.cpp)
    target_include_directories(stonekeep_trg PUBLIC
        "${CMAKE_SOURCE_DIR}/third_party/trg-launcher/include")
    target_link_libraries(stonekeep_trg PUBLIC stonekeep_imgui)
    set_target_properties(stonekeep_trg PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(stonekeep_trg PRIVATE /w)
    else()
        target_compile_options(stonekeep_trg PRIVATE -w)
    endif()
    if(WIN32)
        target_link_libraries(stonekeep_trg PRIVATE shell32 ole32 comdlg32 winhttp)
    endif()

    add_library(stonekeep_miniz STATIC third_party/miniz/miniz.c)
    target_include_directories(stonekeep_miniz PUBLIC "${CMAKE_SOURCE_DIR}/third_party/miniz")
    if(MSVC)
        target_compile_options(stonekeep_miniz PRIVATE /w)
    else()
        target_compile_options(stonekeep_miniz PRIVATE -w)
    endif()

    # The automatic updater: Catherine Full Body's, with this port's names and protected player files.
    set(STONEKEEP_UPDATER_SOURCES
        src/launcher/update_config.cpp
        src/launcher/updater/github_release.cpp
        src/launcher/updater/install_transaction.cpp
        src/launcher/updater/json.cpp
        src/launcher/updater/sha256.cpp
        src/launcher/updater/update_controller.cpp
        src/launcher/updater/update_job.cpp
        src/launcher/updater/update_paths.cpp
        src/launcher/updater/update_platform.cpp
        src/launcher/updater/update_ui.cpp
        src/launcher/updater/update_zip.cpp
        src/launcher/updater/version.cpp)
    add_library(stonekeep_updater STATIC ${STONEKEEP_UPDATER_SOURCES})
    target_include_directories(stonekeep_updater PUBLIC "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/launcher")
    target_link_libraries(stonekeep_updater PUBLIC stonekeep_core stonekeep_trg stonekeep_miniz)
    target_compile_definitions(stonekeep_updater PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(stonekeep_updater PRIVATE ${STONEKEEP_WARNINGS})

    if(WIN32)
        # The self-update helper: copied out of the installation and run after the program exits, so it is linked
        # statically and needs no DLL of the release it replaces. The AppImage is replaced by the launcher itself.
        add_executable(trg-updater WIN32
            src/launcher/updater/helper_main.cpp
            src/launcher/updater/install_transaction.cpp
            src/launcher/updater/sha256.cpp
            src/launcher/updater/update_job.cpp
            src/launcher/updater/update_paths.cpp
            src/launcher/updater/update_platform.cpp)
        target_include_directories(trg-updater PRIVATE "${CMAKE_SOURCE_DIR}/src/launcher")
        target_link_libraries(trg-updater PRIVATE shell32)
        target_link_options(trg-updater PRIVATE -static
            "$<$<CONFIG:Release>:-Wl,--strip-all;-Wl,--build-id;-Wl,--no-insert-timestamp>")
        target_compile_options(trg-updater PRIVATE ${STONEKEEP_WARNINGS})
        if(TARGET stonekeep)
            add_dependencies(stonekeep trg-updater)
        endif()
    endif()

    # The launcher's pages without its window, for the launcher and the headless tests.
    add_library(stonekeep_launcher_pages STATIC
        src/launcher/bug_report.cpp
        src/launcher/bug_report_client.cpp
        src/launcher/bug_report_facts.cpp
        src/launcher/bug_report_page.cpp
        src/launcher/folder_browser.cpp
        src/launcher/header_art.cpp
        src/launcher/http_post.cpp
        src/launcher/install_chooser.cpp
        src/launcher/json_lite.cpp
        src/launcher/launcher_pages.cpp
        src/launcher/log_scrubber.cpp
        src/launcher/my_reports_page.cpp
        src/launcher/page_icons.cpp
        src/launcher/report_history.cpp
        src/launcher/save_backup.cpp
        src/launcher/save_edit.cpp
        src/launcher/save_editor_page.cpp
        src/launcher/save_game.cpp
        src/launcher/save_import.cpp
        src/launcher/settings_store.cpp
        "${STONEKEEP_PAGE_ICON_SOURCE}"
        "${STONEKEEP_HEADER_ART_SOURCE}")
    target_include_directories(stonekeep_launcher_pages PUBLIC "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/launcher"
                               "${CMAKE_SOURCE_DIR}/third_party")
    target_link_libraries(stonekeep_launcher_pages PUBLIC stonekeep_core stonekeep_common stonekeep_trg stonekeep_updater)
    if(WIN32)
        target_link_libraries(stonekeep_launcher_pages PRIVATE winhttp bcrypt advapi32)
    else()
        # The Bug Report page's HTTPS; without it reports could not be sent from Linux.
        find_package(OpenSSL REQUIRED)
        target_link_libraries(stonekeep_launcher_pages PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        target_compile_definitions(stonekeep_launcher_pages PRIVATE SK_HAVE_OPENSSL)
    endif()
    target_compile_definitions(stonekeep_launcher_pages PRIVATE _CRT_SECURE_NO_WARNINGS)
    set_source_files_properties(src/launcher/folder_browser.cpp src/launcher/header_art.cpp src/launcher/install_chooser.cpp src/launcher/launcher_pages.cpp src/launcher/settings_store.cpp
                                src/launcher/bug_report.cpp src/launcher/bug_report_client.cpp src/launcher/bug_report_facts.cpp
                                src/launcher/bug_report_page.cpp src/launcher/http_post.cpp src/launcher/json_lite.cpp
                                src/launcher/log_scrubber.cpp src/launcher/my_reports_page.cpp src/launcher/report_history.cpp
                                src/launcher/save_backup.cpp src/launcher/save_edit.cpp src/launcher/save_editor_page.cpp
                                src/launcher/save_game.cpp src/launcher/save_import.cpp
                                PROPERTIES COMPILE_OPTIONS "${STONEKEEP_WARNINGS}")
endif()

add_executable(stonekeep_validate EXCLUDE_FROM_ALL tools/validate.cpp)
target_link_libraries(stonekeep_validate PRIVATE stonekeep_core)

add_executable(stonekeep_translation_pack EXCLUDE_FROM_ALL tools/translation_pack.cpp)
target_link_libraries(stonekeep_translation_pack PRIVATE stonekeep_core)
target_compile_options(stonekeep_translation_pack PRIVATE ${STONEKEEP_WARNINGS})

if(STONEKEEP_BUILD_TESTS)
    enable_testing()
    add_executable(stonekeep_core_tests tests/core_tests.cpp)
    target_link_libraries(stonekeep_core_tests PRIVATE stonekeep_core)
    add_test(NAME core COMMAND stonekeep_core_tests)

    # The launcher with the updater pointed at a prepared folder's loopback server; opened by hand, never packaged.
    add_executable(stonekeep_updater_ui EXCLUDE_FROM_ALL
        tests/updater_ui_main.cpp tests/update_ui_config.cpp src/launcher/main.cpp)
    target_link_libraries(stonekeep_updater_ui PRIVATE stonekeep_launcher_pages)
    target_compile_definitions(stonekeep_updater_ui PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(stonekeep_updater_ui PRIVATE ${STONEKEEP_WARNINGS})
    add_dependencies(stonekeep_updater_ui libfluidsynth)
    if(WIN32)
        set_target_properties(stonekeep_updater_ui PROPERTIES WIN32_EXECUTABLE ON)
        target_sources(stonekeep_updater_ui PRIVATE src/stonekeep.rc)
        add_dependencies(stonekeep_updater_ui trg-updater)
    endif()

    add_executable(stonekeep_storage_tests tests/storage_tests.cpp)
    target_link_libraries(stonekeep_storage_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_storage_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME storage COMMAND stonekeep_storage_tests)

    add_executable(stonekeep_discovery_tests tests/discovery_tests.cpp)
    target_link_libraries(stonekeep_discovery_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_discovery_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME discovery COMMAND stonekeep_discovery_tests)

    add_executable(stonekeep_media_tests tests/media_tests.cpp)
    target_link_libraries(stonekeep_media_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_media_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME media COMMAND stonekeep_media_tests)

    add_executable(stonekeep_retail_tests tests/retail_tests.cpp)
    target_link_libraries(stonekeep_retail_tests PRIVATE stonekeep_core stonekeep_miniz)
    target_compile_definitions(stonekeep_retail_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_retail_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME retail COMMAND stonekeep_retail_tests)

    add_executable(stonekeep_l10n_tests tests/l10n_tests.cpp)
    target_include_directories(stonekeep_l10n_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime")
    target_link_libraries(stonekeep_l10n_tests PRIVATE stonekeep_core)
    target_compile_definitions(stonekeep_l10n_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_l10n_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME l10n COMMAND stonekeep_l10n_tests)
    # The French release's own files (read only), found under STONEKEEP_EDITIONS or game/prepared.
    add_test(NAME french_resources COMMAND stonekeep_l10n_tests --french)

    add_executable(stonekeep_german_text_tests tests/german_text_tests.cpp)
    target_link_libraries(stonekeep_german_text_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_german_text_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME german_text COMMAND stonekeep_german_text_tests)
    # The German release itself, found under STONEKEEP_EDITIONS (read only).
    add_test(NAME german_text_release COMMAND stonekeep_german_text_tests --release)

    # The game's and the launcher's main.cpp as the tests compile everything: objects only, nothing is linked or run.
    add_library(stonekeep_product_objects OBJECT src/runtime/main.cpp src/runtime/text_setup.cpp src/launcher/main.cpp)
    target_include_directories(stonekeep_product_objects PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${CMAKE_SOURCE_DIR}/src/launcher" "${CMAKE_SOURCE_DIR}/third_party"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_product_objects PRIVATE stonekeep_core stonekeep_present stonekeep_audio
                          stonekeep_launcher_pages SDL3::SDL3)
    target_compile_definitions(stonekeep_product_objects PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(stonekeep_product_objects PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME product_compile COMMAND ${CMAKE_COMMAND} -E md5sum $<TARGET_OBJECTS:stonekeep_product_objects>
             COMMAND_EXPAND_LISTS)

    add_executable(stonekeep_french_text_tests tests/french_text_tests.cpp src/runtime/text_setup.cpp)
    target_include_directories(stonekeep_french_text_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_french_text_tests PRIVATE stonekeep_core stonekeep_common)
    target_compile_definitions(stonekeep_french_text_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_french_text_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME french_text COMMAND stonekeep_french_text_tests)
    # The French release itself, found under STONEKEEP_EDITIONS or game/prepared (read only).
    add_test(NAME french_text_release COMMAND stonekeep_french_text_tests --release)

    # The presenter, the overlay, the F10 menu, the hotkeys and the pad: compiled whole (each system's presenter
    # included) and tested headless; nothing opens a window, a device or a controller.
    add_executable(stonekeep_present_tests tests/present_tests.cpp)
    target_link_libraries(stonekeep_present_tests PRIVATE stonekeep_present stonekeep_core)
    target_compile_definitions(stonekeep_present_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_present_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME present COMMAND stonekeep_present_tests)

    # What the Linux port adds beside the Windows code, checked on both: SDL key tables, the pad's F10 chord, the
    # one-session lock and the launcher's own folder picker.
    add_executable(stonekeep_platform_tests tests/platform_tests.cpp)
    target_link_libraries(stonekeep_platform_tests PRIVATE stonekeep_launcher_pages stonekeep_present)
    target_compile_definitions(stonekeep_platform_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_platform_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME platform COMMAND stonekeep_platform_tests)

    # A headless stand-in for the restarted program: it records its arguments and exits.
    add_executable(stonekeep_update_restart_marker tests/update_restart_marker.cpp)
    target_compile_options(stonekeep_update_restart_marker PRIVATE ${STONEKEEP_WARNINGS})
    if(WIN32)
        set_target_properties(stonekeep_update_restart_marker PROPERTIES WIN32_EXECUTABLE ON)
        target_link_libraries(stonekeep_update_restart_marker PRIVATE shell32)
        target_link_options(stonekeep_update_restart_marker PRIVATE -static)
    endif()

    # Versions, release JSON, SHA-256, ZIP safety, staging, jobs, rollback and the AppImage swap; no network.
    add_executable(stonekeep_update_tests tests/update_tests.cpp)
    target_link_libraries(stonekeep_update_tests PRIVATE stonekeep_updater)
    target_compile_definitions(stonekeep_update_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_update_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME update COMMAND stonekeep_update_tests)

    # Update failures against a scripted loopback HTTP server: errors, dropped connections, stalls and redirects.
    add_executable(stonekeep_update_network_tests tests/update_network_tests.cpp)
    target_link_libraries(stonekeep_update_network_tests PRIVATE stonekeep_updater)
    target_compile_definitions(stonekeep_update_network_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_update_network_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME update_network COMMAND stonekeep_update_network_tests)

    add_executable(stonekeep_download_tests tests/download_tests.cpp)
    target_link_libraries(stonekeep_download_tests PRIVATE stonekeep_trg stonekeep_core)
    target_compile_definitions(stonekeep_download_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_download_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME download COMMAND stonekeep_download_tests)

    if(WIN32)
        target_link_libraries(stonekeep_update_network_tests PRIVATE shell32 ws2_32)
        target_link_libraries(stonekeep_download_tests PRIVATE ws2_32)
        target_compile_definitions(stonekeep_update_network_tests PRIVATE
            "STONEKEEP_UPDATER_EXE=\"$<TARGET_FILE:trg-updater>\""
            "STONEKEEP_MARKER_EXE=\"$<TARGET_FILE:stonekeep_update_restart_marker>\"")
        add_dependencies(stonekeep_update_network_tests trg-updater stonekeep_update_restart_marker)

        # The production helper against isolated installations, a synthetic newer package and the restart marker.
        add_executable(stonekeep_update_helper_tests tests/update_helper_tests.cpp)
        target_link_libraries(stonekeep_update_helper_tests PRIVATE stonekeep_updater)
        target_compile_definitions(stonekeep_update_helper_tests PRIVATE
            "STONEKEEP_UPDATER_EXE=\"$<TARGET_FILE:trg-updater>\""
            "STONEKEEP_MARKER_EXE=\"$<TARGET_FILE:stonekeep_update_restart_marker>\""
            "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
        target_compile_options(stonekeep_update_helper_tests PRIVATE ${STONEKEEP_WARNINGS})
        add_dependencies(stonekeep_update_helper_tests trg-updater stonekeep_update_restart_marker)
        add_test(NAME update_helper COMMAND stonekeep_update_helper_tests)
        set_tests_properties(update_helper PROPERTIES TIMEOUT 120)
    else()
        find_package(OpenSSL REQUIRED)
        target_link_libraries(stonekeep_download_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads ${CMAKE_DL_LIBS})
        target_compile_definitions(stonekeep_update_tests PRIVATE
            "STONEKEEP_MARKER_EXE=\"$<TARGET_FILE:stonekeep_update_restart_marker>\"")
        add_dependencies(stonekeep_update_tests stonekeep_update_restart_marker)
    endif()
    set_tests_properties(update update_network download PROPERTIES TIMEOUT 120)

    # The compass, the minimap and the navigation source, headless.
    add_executable(stonekeep_navigation_tests tests/navigation_tests.c)
    target_link_libraries(stonekeep_navigation_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_navigation_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME navigation COMMAND stonekeep_navigation_tests)

    # Waypoints, routes and the map panel, headless.
    add_executable(stonekeep_waypoint_tests tests/waypoint_tests.c)
    target_link_libraries(stonekeep_waypoint_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_waypoint_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME waypoints COMMAND stonekeep_waypoint_tests)

    # The campaign's objectives: the table, the tracker, party_has over a guest of its own, the saved floors, the texts.
    add_executable(stonekeep_objective_tests tests/objective_tests.c)
    target_link_libraries(stonekeep_objective_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_objective_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME objectives COMMAND stonekeep_objective_tests)

    # The gate planner behind the objectives' proven actions (a secret wall, a key on a lock), on a floor shaped like level02.
    add_executable(stonekeep_gates_tests tests/gates_tests.c)
    target_link_libraries(stonekeep_gates_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_gates_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME gates COMMAND stonekeep_gates_tests)

    # The modern inventory and Item Highlight over a guest of their own: reading, views, plans, layout, input.
    add_executable(stonekeep_inventory_tests tests/inventory_tests.c)
    target_link_libraries(stonekeep_inventory_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_inventory_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME inventory COMMAND stonekeep_inventory_tests)

    # The journal's state and what the HUD and the Enhanced composition do while it is up, headless.
    add_executable(stonekeep_journal_tests tests/journal_tests.c)
    target_link_libraries(stonekeep_journal_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_journal_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME journal COMMAND stonekeep_journal_tests)
    find_package(Python3 COMPONENTS Interpreter QUIET)

    # The compass and the minimap drawn by the real overlay on a device with no window: over a capture, or checked
    # pixel by pixel over a level of its own (--self-test).
    add_executable(stonekeep_nav_evidence tools/nav_evidence.cpp)
    target_include_directories(stonekeep_nav_evidence PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(stonekeep_nav_evidence PRIVATE stonekeep_present)
    target_compile_options(stonekeep_nav_evidence PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME navigation_overlay COMMAND stonekeep_nav_evidence --self-test)

    # Direct3D 11 only: the movie and scene evidence tools.
    if(WIN32)
        add_executable(stonekeep_video_evidence tools/video_evidence.cpp)
        target_link_libraries(stonekeep_video_evidence PRIVATE stonekeep_present)

        add_executable(stonekeep_scene_evidence tools/scene_evidence.cpp)
        target_include_directories(stonekeep_scene_evidence PRIVATE "${CMAKE_SOURCE_DIR}/src")
        target_link_libraries(stonekeep_scene_evidence PRIVATE stonekeep_present)
    endif()

    add_executable(stonekeep_sprite_tests tests/sprite_code_tests.cpp src/runtime/sprite_code.c)
    target_include_directories(stonekeep_sprite_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    add_test(NAME sprite_code COMMAND stonekeep_sprite_tests)

    add_executable(stonekeep_gfx_tests tests/gfx_scene_tests.cpp)
    target_include_directories(stonekeep_gfx_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(stonekeep_gfx_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_gfx_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME gfx_scene COMMAND stonekeep_gfx_tests)

    add_executable(stonekeep_npc_animation_tests tests/npc_animation_tests.cpp src/runtime/gfx_trace.c)
    target_include_directories(stonekeep_npc_animation_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_npc_animation_tests PRIVATE stonekeep_present)
    target_compile_definitions(stonekeep_npc_animation_tests PRIVATE _CRT_SECURE_NO_WARNINGS "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_npc_animation_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME npc_animation COMMAND stonekeep_npc_animation_tests)

    add_executable(stonekeep_video_pass_tests tests/video_pass_tests.cpp)
    target_link_libraries(stonekeep_video_pass_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_video_pass_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME video_pass COMMAND stonekeep_video_pass_tests)

    add_executable(stonekeep_codegen_tests tests/codegen_tests.c)
    target_compile_options(stonekeep_codegen_tests PRIVATE ${STONEKEEP_WARNINGS} -O2)
    add_test(NAME codegen COMMAND stonekeep_codegen_tests)

    if(WIN32)
        add_executable(stonekeep_crash_guard_tests tests/crash_guard_tests.cpp src/runtime/crash_guard.c)
    else()
        add_executable(stonekeep_crash_guard_tests tests/crash_guard_tests.cpp src/runtime/crash_guard_posix.c)
    endif()
    target_include_directories(stonekeep_crash_guard_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_crash_guard_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_crash_guard_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME crash_guard COMMAND stonekeep_crash_guard_tests)
    set_tests_properties(crash_guard PROPERTIES TIMEOUT 120)

    add_executable(stonekeep_hmi_tests tests/hmi_host_tests.cpp src/runtime/hmi_host.c)
    target_include_directories(stonekeep_hmi_tests PRIVATE "${CMAKE_SOURCE_DIR}/src"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    add_test(NAME hmi_host COMMAND stonekeep_hmi_tests)

    add_executable(stonekeep_audio_tests tests/audio_tests.cpp src/runtime/midi_out.c src/runtime/sk_audio.c src/runtime/sk_audio_diag.c)
    target_include_directories(stonekeep_audio_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(stonekeep_audio_tests PRIVATE stonekeep_audio)
    if(WIN32)
        target_link_libraries(stonekeep_audio_tests PRIVATE winmm)
    endif()
    add_test(NAME audio COMMAND stonekeep_audio_tests)

    add_executable(stonekeep_synth_tests tests/synth_tests.cpp)
    target_include_directories(stonekeep_synth_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime")
    target_link_libraries(stonekeep_synth_tests PRIVATE stonekeep_audio)
    target_compile_definitions(stonekeep_synth_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_synth_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME synth COMMAND stonekeep_synth_tests)

    add_executable(stonekeep_opl_tests tests/opl_tests.cpp src/runtime/midi_out.c src/runtime/sk_music.c)
    target_include_directories(stonekeep_opl_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime")
    target_link_libraries(stonekeep_opl_tests PRIVATE stonekeep_audio)
    if(WIN32)
        target_link_libraries(stonekeep_opl_tests PRIVATE winmm)
    endif()
    target_compile_options(stonekeep_opl_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME opl COMMAND stonekeep_opl_tests)

    add_executable(stonekeep_speech_wav tools/speech_wav.cpp)
    target_include_directories(stonekeep_speech_wav PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime")
    target_link_libraries(stonekeep_speech_wav PRIVATE stonekeep_audio)

    add_executable(stonekeep_speech_tests tests/speech_tests.cpp src/runtime/dialogue_skip.c)
    target_include_directories(stonekeep_speech_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime")
    target_link_libraries(stonekeep_speech_tests PRIVATE stonekeep_audio stonekeep_core)
    target_compile_definitions(stonekeep_speech_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_speech_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME speech COMMAND stonekeep_speech_tests)
    add_test(NAME french_speech COMMAND stonekeep_speech_tests --french)

    add_executable(stonekeep_dialogue_skip_tests tests/dialogue_skip_tests.cpp src/runtime/dialogue_skip.c)
    target_include_directories(stonekeep_dialogue_skip_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_link_libraries(stonekeep_dialogue_skip_tests PRIVATE Threads::Threads)
    target_compile_options(stonekeep_dialogue_skip_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME dialogue_skip COMMAND stonekeep_dialogue_skip_tests)

    foreach(audio_test audio_pacer audio_backend audio_portable)
        add_executable(stonekeep_${audio_test}_tests tests/${audio_test}_tests.c)
        target_include_directories(stonekeep_${audio_test}_tests PRIVATE "${CMAKE_SOURCE_DIR}/src/runtime/audio")
        target_link_libraries(stonekeep_${audio_test}_tests PRIVATE stonekeep_audio)
        add_test(NAME ${audio_test} COMMAND stonekeep_${audio_test}_tests)
    endforeach()

    add_executable(stonekeep_sos_tests tests/sos_host_tests.cpp src/runtime/sos_host.c src/runtime/sk_music.c
                   src/runtime/midi_out.c src/runtime/sk_audio.c src/runtime/sk_audio_diag.c src/runtime/sk_levels.c
                   src/runtime/dialogue_skip.c)
    target_include_directories(stonekeep_sos_tests PRIVATE "${CMAKE_SOURCE_DIR}/src"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_sos_tests PRIVATE stonekeep_audio stonekeep_core)
    target_compile_definitions(stonekeep_sos_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    if(WIN32)
        target_link_libraries(stonekeep_sos_tests PRIVATE winmm)
    endif()
    add_test(NAME sos_host COMMAND stonekeep_sos_tests)
    add_test(NAME french_speech_host COMMAND stonekeep_sos_tests --french)

    add_executable(stonekeep_infinite_health_tests tests/infinite_health_tests.cpp src/runtime/infinite_health.c)
    target_include_directories(stonekeep_infinite_health_tests PRIVATE "${CMAKE_SOURCE_DIR}/src"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_compile_options(stonekeep_infinite_health_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME infinite_health COMMAND stonekeep_infinite_health_tests)

    add_executable(stonekeep_damage_multiplier_tests tests/damage_multiplier_tests.cpp src/runtime/damage_multiplier.c)
    target_include_directories(stonekeep_damage_multiplier_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_damage_multiplier_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_damage_multiplier_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME damage_multiplier COMMAND stonekeep_damage_multiplier_tests)

    # The swing's own generated routines, copied unchanged, run against the real overrides (tests/melee_flow_tests.cpp).
    file(GLOB STONEKEEP_LIFTED_SOURCES CONFIGURE_DEPENDS "${STONEKEEP_RECOMP_DIR}/recomp_*.c")
    if(STONEKEEP_LIFTED_SOURCES AND Python3_EXECUTABLE)
    set(STONEKEEP_MELEE_LIFTED "${CMAKE_BINARY_DIR}/melee_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_MELEE_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_MELEE_LIFTED}" 415607 41554E 4155C9 4154C6 415509 41550F 415545 41554A 4156C2 4359B0
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES}
        VERBATIM)
    add_executable(stonekeep_melee_flow_tests tests/melee_flow_tests.cpp src/runtime/damage_multiplier.c "${STONEKEEP_MELEE_LIFTED}")
    target_include_directories(stonekeep_melee_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_link_libraries(stonekeep_melee_flow_tests PRIVATE stonekeep_present)
    target_compile_options(stonekeep_melee_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    set_source_files_properties("${STONEKEEP_MELEE_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    add_test(NAME melee_flow COMMAND stonekeep_melee_flow_tests)

    # The damage routine 0x4367A0 itself, with the real override, against the rows the original executable gives
    # (tests/test_ally_health.py writes tests/ally_health_cases.txt; tests/ally_flow_tests.cpp checks them).
    set(STONEKEEP_ALLY_LIFTED "${CMAKE_BINARY_DIR}/ally_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_ALLY_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_ALLY_LIFTED}" 4367A0
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES}
        VERBATIM)
    add_executable(stonekeep_ally_flow_tests tests/ally_flow_tests.cpp src/runtime/infinite_health.c "${STONEKEEP_ALLY_LIFTED}")
    target_include_directories(stonekeep_ally_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_compile_options(stonekeep_ally_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    target_compile_definitions(stonekeep_ally_flow_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    set_source_files_properties("${STONEKEEP_ALLY_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    add_test(NAME ally_flow COMMAND stonekeep_ally_flow_tests)

    # The journal's key handler 0x422554 against the original executable's rows (tests/test_journal.py writes
    # tests/journal_cases.txt), and the host's wrappers of 0x40601E and 0x41B000 with their real sources (tests/journal_flow_tests.cpp).
    set(STONEKEEP_JOURNAL_LIFTED "${CMAKE_BINARY_DIR}/journal_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_JOURNAL_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_JOURNAL_LIFTED}" 422554
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES}
        VERBATIM)
    add_executable(stonekeep_journal_flow_tests tests/journal_flow_tests.cpp src/runtime/journal_state.c
                   src/runtime/journal_hook.c src/runtime/exit_text.c src/runtime/guest_format.c "${STONEKEEP_JOURNAL_LIFTED}")
    target_include_directories(stonekeep_journal_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_compile_options(stonekeep_journal_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    target_compile_definitions(stonekeep_journal_flow_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    set_source_files_properties("${STONEKEEP_JOURNAL_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    add_test(NAME journal_flow COMMAND stonekeep_journal_flow_tests)

    # A creature's drawing, from its record to the generated blit code, with the real gfx_trace.c (tests/npc_animation_tests.cpp).
    set(STONEKEEP_NPC_LIFTED "${CMAKE_BINARY_DIR}/npc_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_NPC_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_NPC_LIFTED}" --close --lookup npc_lifted_lookup
                4201E0 4200C0 41EDC0 41EE40 4670F0 496C10 496B90 41F0A0 416930 416950 416970 416980 416990 4169A0 417510 417520
                416B90 416510 416486 419DB0 418EA0 419190 418700 418750 418A30 418DD0 418C40 419340 419420 419670 419820 4199E0
                419BB0 4190D0
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES} "${STONEKEEP_RECOMP_DIR}/image_data.c"
        VERBATIM)
    add_executable(stonekeep_npc_animation_flow_tests tests/npc_animation_tests.cpp src/runtime/gfx_trace.c src/runtime/sprite_code.c
                   src/runtime/sprite_host.c "${STONEKEEP_RECOMP_DIR}/image_data.c" "${STONEKEEP_NPC_LIFTED}")
    target_include_directories(stonekeep_npc_animation_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_link_libraries(stonekeep_npc_animation_flow_tests PRIVATE stonekeep_present)
    target_compile_definitions(stonekeep_npc_animation_flow_tests PRIVATE STONEKEEP_NPC_LIFTED _CRT_SECURE_NO_WARNINGS
                               "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_npc_animation_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    set_source_files_properties("${STONEKEEP_NPC_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    add_test(NAME npc_animation_flow COMMAND stonekeep_npc_animation_flow_tests)

    set(STONEKEEP_SAVE_CLICK_LIFTED "${CMAKE_BINARY_DIR}/save_click_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_SAVE_CLICK_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_SAVE_CLICK_LIFTED}" 408219 407F6A 4048EE
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES}
        VERBATIM)
    add_executable(stonekeep_save_click_flow_tests tests/save_click_tests.cpp src/runtime/menu_state.c "${STONEKEEP_SAVE_CLICK_LIFTED}")
    target_include_directories(stonekeep_save_click_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_link_libraries(stonekeep_save_click_flow_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_save_click_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    target_compile_definitions(stonekeep_save_click_flow_tests PRIVATE STONEKEEP_SAVE_CLICK_LIFTED)
    set_source_files_properties("${STONEKEEP_SAVE_CLICK_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    add_test(NAME save_click_flow COMMAND stonekeep_save_click_flow_tests)

    # A whole save by the recompiled Save screen and C library on the real dos32.c, redirect and save guard (tests/save_flow_tests.cpp).
    # --stop names what the test stands in for, --trap other pages and editing, which a save never reaches.
    set(STONEKEEP_SAVE_FLOW_LIFTED "${CMAKE_BINARY_DIR}/save_flow_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_SAVE_FLOW_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_SAVE_FLOW_LIFTED}" --follow --table save_flow_routines
                --stop 469B13,469458,48C984,4094EF,409180,44D378,41B000,4AC110,4AC0B2,40F150
                --trap 40492E,406C7C,406EE5,407894,407BC0,408346,4083D4,40843E,408474,40848F,40856F,408682,4086E4,4087B9,409320,409B38,40A35D,40A363,40A372,40A383,40A392,40A3A3,40AC1B,40B97F,40BAEA,40BD4E,40C2C3,41AF20,4262F2,430A9D,46909B
                40A080 408EFF
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES} "${STONEKEEP_RECOMP_DIR}/image_data.c"
        VERBATIM)
    add_executable(stonekeep_save_flow_tests tests/save_flow_tests.cpp tests/support/dos32_host.c src/runtime/menu_state.c
                   "${STONEKEEP_RECOMP_DIR}/image_data.c" "${STONEKEEP_SAVE_FLOW_LIFTED}")
    target_include_directories(stonekeep_save_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_link_libraries(stonekeep_save_flow_tests PRIVATE stonekeep_core)
    target_compile_definitions(stonekeep_save_flow_tests PRIVATE _CRT_SECURE_NO_WARNINGS "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_save_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    set_source_files_properties(tests/support/dos32_host.c PROPERTIES COMPILE_OPTIONS "-w")
    set_source_files_properties("${STONEKEEP_SAVE_FLOW_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    if(WIN32)
        target_link_libraries(stonekeep_save_flow_tests PRIVATE winmm)
    else()
        target_link_libraries(stonekeep_save_flow_tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    add_test(NAME save_flow COMMAND stonekeep_save_flow_tests)
    set_tests_properties(save_flow PROPERTIES TIMEOUT 120)

    # The program from its entry point through saves and loads in separate processes, on game/prepared (tests/save_load_flow_tests.cpp).
    # --tables: the cell, compressor, text and object routines and the C library's start and end; --trap: the drawing of creatures.
    set(STONEKEEP_SAVE_LOAD_FLOW_LIFTED "${CMAKE_BINARY_DIR}/save_load_flow_lifted.c")
    add_custom_command(OUTPUT "${STONEKEEP_SAVE_LOAD_FLOW_LIFTED}"
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" --gen "${STONEKEEP_RECOMP_DIR}"
                --out "${STONEKEEP_SAVE_LOAD_FLOW_LIFTED}" --follow --table save_load_routines
                --tables 4EF10E:560,4F6570:256,4ECB14:38,4F1E36:167:46,5036D2:7:6
                --stop 466D10,467520,416370,428EC0,41B000,469458,469B13,46A560,48C984 --trap 483AF0
                4A87F0 46C355 4A86A2
        DEPENDS "${CMAKE_SOURCE_DIR}/tools/extract_lifted.py" ${STONEKEEP_LIFTED_SOURCES} "${STONEKEEP_RECOMP_DIR}/image_data.c"
        VERBATIM)
    add_executable(stonekeep_save_load_flow_tests tests/save_load_flow_tests.cpp tests/support/dos32_host.c src/runtime/menu_state.c
                   src/runtime/noclip.c src/runtime/noclip_policy.c src/runtime/floor_entry.c src/runtime/sprite_code.c src/runtime/sprite_host.c
                   src/runtime/inventory.c src/runtime/inventory_hook.c src/runtime/journal_hook.c src/runtime/journal_state.c
                   src/runtime/text_setup.cpp
                   "${STONEKEEP_RECOMP_DIR}/image_data.c" "${STONEKEEP_SAVE_LOAD_FLOW_LIFTED}")
    target_include_directories(stonekeep_save_load_flow_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32" "${STONEKEEP_RECOMP_DIR}")
    target_link_libraries(stonekeep_save_load_flow_tests PRIVATE stonekeep_core stonekeep_common)
    target_compile_definitions(stonekeep_save_load_flow_tests PRIVATE _CRT_SECURE_NO_WARNINGS "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_save_load_flow_tests PRIVATE ${STONEKEEP_WARNINGS})
    # Most of the game in one file: unoptimized, it compiles in seconds.
    set_source_files_properties("${STONEKEEP_SAVE_LOAD_FLOW_LIFTED}" PROPERTIES
        COMPILE_OPTIONS "-w;-O0;-fno-strict-aliasing;-fwrapv;-foptimize-sibling-calls")
    if(WIN32)
        target_link_libraries(stonekeep_save_load_flow_tests PRIVATE winmm shell32)
    else()
        target_link_libraries(stonekeep_save_load_flow_tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    add_test(NAME save_load_flow COMMAND stonekeep_save_load_flow_tests)
    set_tests_properties(save_load_flow PROPERTIES TIMEOUT 300)
    # The original French release (read only): its CD imported by the product's importer into a temporary folder, then a campaign on it.
    add_test(NAME french_campaign COMMAND stonekeep_save_load_flow_tests --french)
    set_tests_properties(french_campaign PROPERTIES TIMEOUT 450)
    endif()

    add_executable(stonekeep_save_click_tests tests/save_click_tests.cpp src/runtime/menu_state.c)
    target_include_directories(stonekeep_save_click_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_save_click_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_save_click_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME save_click COMMAND stonekeep_save_click_tests)

    add_executable(stonekeep_dos32_files_tests tests/dos32_files_tests.c)
    target_include_directories(stonekeep_dos32_files_tests PRIVATE "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_compile_definitions(stonekeep_dos32_files_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_compile_options(stonekeep_dos32_files_tests PRIVATE -w)
    if(WIN32)
        target_link_libraries(stonekeep_dos32_files_tests PRIVATE winmm)
    else()
        target_link_libraries(stonekeep_dos32_files_tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/dos32_files")
    add_test(NAME dos32_files COMMAND stonekeep_dos32_files_tests "${CMAKE_BINARY_DIR}/dos32_files")

    # The redirect of the player's files (save_vfs MapDosPath) against the real dos32.c, at and beyond the DOS layer's path limit.
    add_executable(stonekeep_save_redirect_tests tests/save_redirect_tests.cpp tests/support/dos32_host.c)
    target_include_directories(stonekeep_save_redirect_tests PRIVATE "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_save_redirect_tests PRIVATE stonekeep_core)
    target_compile_definitions(stonekeep_save_redirect_tests PRIVATE _CRT_SECURE_NO_WARNINGS "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_save_redirect_tests PRIVATE ${STONEKEEP_WARNINGS})
    set_source_files_properties(tests/support/dos32_host.c PROPERTIES COMPILE_OPTIONS "-w")
    if(WIN32)
        target_link_libraries(stonekeep_save_redirect_tests PRIVATE winmm)
    else()
        target_link_libraries(stonekeep_save_redirect_tests PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    endif()
    add_test(NAME save_redirect COMMAND stonekeep_save_redirect_tests)
    set_tests_properties(save_redirect PROPERTIES TIMEOUT 120)

    add_executable(stonekeep_door_unlock_tests tests/door_unlock_tests.cpp src/runtime/door_unlock.c
                   src/runtime/door_policy.c)
    target_include_directories(stonekeep_door_unlock_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_compile_options(stonekeep_door_unlock_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME door_unlock COMMAND stonekeep_door_unlock_tests)

    add_executable(stonekeep_noclip_tests tests/noclip_tests.cpp src/runtime/noclip.c src/runtime/noclip_policy.c)
    target_include_directories(stonekeep_noclip_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_compile_options(stonekeep_noclip_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME noclip COMMAND stonekeep_noclip_tests)

    add_executable(stonekeep_exit_text_tests tests/exit_text_tests.cpp src/runtime/exit_text.c src/runtime/guest_format.c)
    target_include_directories(stonekeep_exit_text_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_exit_text_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_exit_text_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME exit_text COMMAND stonekeep_exit_text_tests)

    add_executable(stonekeep_movie_clock_tests tests/movie_clock_tests.cpp src/runtime/movie_clock.c)
    target_include_directories(stonekeep_movie_clock_tests PRIVATE "${CMAKE_SOURCE_DIR}/src" "${CMAKE_SOURCE_DIR}/src/runtime"
                               "${PCRECOMP}/runtime/recomp32" "${PCRECOMP}/runtime/dos32")
    target_link_libraries(stonekeep_movie_clock_tests PRIVATE stonekeep_core)
    target_compile_options(stonekeep_movie_clock_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME movie_clock COMMAND stonekeep_movie_clock_tests)

    add_executable(stonekeep_levels_tests tests/levels_tests.cpp src/runtime/sk_levels.c
                   src/runtime/present/pointer_follow.c)
    target_include_directories(stonekeep_levels_tests PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_options(stonekeep_levels_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME levels COMMAND stonekeep_levels_tests)

    add_executable(stonekeep_launcher_tests tests/launcher_tests.cpp)
    target_link_libraries(stonekeep_launcher_tests PRIVATE stonekeep_launcher_pages)
    target_compile_definitions(stonekeep_launcher_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_launcher_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME launcher COMMAND stonekeep_launcher_tests)

    # Settings and saves kept between separate sessions, and the failures of writing them.
    add_executable(stonekeep_persistence_tests tests/persistence_tests.cpp)
    target_link_libraries(stonekeep_persistence_tests PRIVATE stonekeep_launcher_pages)
    target_compile_definitions(stonekeep_persistence_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_persistence_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME persistence COMMAND stonekeep_persistence_tests)
    set_tests_properties(persistence PROPERTIES TIMEOUT 120)

    # The Bug Report page's work without a window or a network: JSON, the service address, log choice, the privacy filter,
    # the report and its preview, the client against a stand-in transport, My reports and the crash dump rules.
    add_executable(stonekeep_bug_report_tests tests/bug_report_tests.cpp)
    target_link_libraries(stonekeep_bug_report_tests PRIVATE stonekeep_launcher_pages)
    target_compile_definitions(stonekeep_bug_report_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_bug_report_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME bug_report COMMAND stonekeep_bug_report_tests)

    # The diagnostics of an edition the catalog does not know: what is fingerprinted and logged for every kind of source, the
    # Bug Report page's use of it without an installed game, and the privacy filter, on synthetic media.
    add_executable(stonekeep_edition_diagnostics_tests tests/edition_diagnostics_tests.cpp)
    target_link_libraries(stonekeep_edition_diagnostics_tests PRIVATE stonekeep_launcher_pages stonekeep_miniz)
    target_compile_definitions(stonekeep_edition_diagnostics_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_edition_diagnostics_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME edition_diagnostics COMMAND stonekeep_edition_diagnostics_tests)

    # The Save Editor's format, slot discovery, edits, backups and restores on synthetic saves in private temporary folders.
    add_executable(stonekeep_save_editor_tests tests/save_editor_tests.cpp)
    target_link_libraries(stonekeep_save_editor_tests PRIVATE stonekeep_launcher_pages)
    target_compile_definitions(stonekeep_save_editor_tests PRIVATE "STONEKEEP_SOURCE_DIR=\"${CMAKE_SOURCE_DIR}\"")
    target_compile_options(stonekeep_save_editor_tests PRIVATE ${STONEKEEP_WARNINGS})
    add_test(NAME save_editor COMMAND stonekeep_save_editor_tests)
endif()
