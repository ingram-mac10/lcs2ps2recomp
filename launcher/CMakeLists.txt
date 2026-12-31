# The launcher (docs/LAUNCHER.md): finds and checks the disc, checks the build tools, runs tools/build.py and starts the
# game. Origin: THIRD_PARTY.md. A project of its own: no generated code, no disc.
#   python3 tools/build.py --launcher        (build/launcher, LCSLauncher in the repository root)
# Linux: X11 or Wayland, Vulkan, FreeType + fontconfig. Windows: Win32, Direct3D 11, DirectWrite (also built on Linux:
# tools/windows_cross.cmake). The system's libraries, nothing downloaded. Layers, each using only
# those below it: screens/ -> ui/ -> render/ -> platform/ -> core/; model/ is the state and the tools it runs.
cmake_minimum_required(VERSION 3.21)
project(lcs_launcher LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(LCS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(GEN "${CMAKE_CURRENT_BINARY_DIR}/gen")
file(MAKE_DIRECTORY "${GEN}")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(NOT WIN32)
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBS REQUIRED IMPORTED_TARGET
    x11 xcursor xrandr wayland-client wayland-cursor xkbcommon freetype2 fontconfig dbus-1)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_get_variable(PROTOCOLS_DIR wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
find_path(VULKAN_INCLUDE vulkan/vulkan_core.h)
if(NOT VULKAN_INCLUDE)
    message(FATAL_ERROR "the Vulkan headers were not found: install libvulkan-dev")
endif()
endif()

# the one ui.hlsl as SPIR-V for Vulkan 1.1, committed (render/compiled/spirv; made by launcher/compile_shaders.py)
if(NOT WIN32)
foreach(stage vs ps)
    add_custom_command(
        OUTPUT "${GEN}/ui_${stage}.spv.h"
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/embed.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/compiled/spirv/ui_${stage}.spv" g_ui_${stage}_spv "${GEN}/ui_${stage}.spv.h"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/render/compiled/spirv/ui_${stage}.spv" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py"
        VERBATIM)
endforeach()
else() # Direct3D: the source itself, compiled when the launcher starts
    add_custom_command(
        OUTPUT "${GEN}/ui_hlsl.h"
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/embed.py"
                "${CMAKE_CURRENT_SOURCE_DIR}/render/d3d11/ui.hlsl" g_ui_hlsl "${GEN}/ui_hlsl.h"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/render/d3d11/ui.hlsl" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py"
        VERBATIM)
endif()
# the animated picture on Home (make_home_gif.py draws it); a picture of your own in art/local/ (git-ignored) goes first
set(HOME_GIF "${CMAKE_CURRENT_SOURCE_DIR}/art/home.gif")
file(GLOB HOME_GIF_LOCAL CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/art/local/home.gif")
if(HOME_GIF_LOCAL)
    set(HOME_GIF "${HOME_GIF_LOCAL}")
endif()
add_custom_command(
    OUTPUT "${GEN}/home_gif.h"
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/embed.py" "${HOME_GIF}" g_home_gif "${GEN}/home_gif.h"
    DEPENDS "${HOME_GIF}" "${CMAKE_CURRENT_SOURCE_DIR}/embed.py"
    VERBATIM)
# the X11 window icon (Wayland's comes from the .desktop entry: the app id)
add_custom_command(
    OUTPUT "${GEN}/launcher_icon.h"
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/make_icon.py" --header "${GEN}/launcher_icon.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/make_icon.py"
    VERBATIM)

# the Wayland protocols the launcher speaks, generated from the system's XML
if(NOT WIN32)
set(PROTOCOL_SOURCES)
foreach(protocol
        "xdg-shell:stable/xdg-shell/xdg-shell.xml"
        "viewporter:stable/viewporter/viewporter.xml"
        "xdg-decoration-unstable-v1:unstable/xdg-decoration/xdg-decoration-unstable-v1.xml"
        "fractional-scale-v1:staging/fractional-scale/fractional-scale-v1.xml"
        "xdg-activation-v1:staging/xdg-activation/xdg-activation-v1.xml"
        "cursor-shape-v1:staging/cursor-shape/cursor-shape-v1.xml"
        "tablet-v2:stable/tablet/tablet-v2.xml|unstable/tablet/tablet-unstable-v2.xml" # cursor-shape refers to it
        "?xdg-toplevel-icon-v1:staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml") # ? optional (1.37+)
    set(_optional FALSE)
    if(protocol MATCHES "^\\?")
        set(_optional TRUE)
        string(SUBSTRING "${protocol}" 1 -1 protocol)
    endif()
    string(REPLACE ":" ";" _parts "${protocol}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _paths)
    string(REPLACE "|" ";" _paths "${_paths}")
    set(_xml "")
    foreach(_candidate ${_paths})
        if(NOT _xml AND EXISTS "${PROTOCOLS_DIR}/${_candidate}")
            set(_xml "${PROTOCOLS_DIR}/${_candidate}")
        endif()
    endforeach()
    if(NOT _xml AND _optional)
        message(STATUS "wayland-protocols without ${_name}: left out")
        continue()
    endif()
    if(NOT _xml)
        message(FATAL_ERROR "${PROTOCOLS_DIR} has no ${_name} (wayland-protocols 1.32 or newer needed)")
    endif()
    if(_name STREQUAL "xdg-toplevel-icon-v1")
        add_compile_definitions(LCS_HAVE_TOPLEVEL_ICON=1)
    endif()
    add_custom_command(
        OUTPUT "${GEN}/${_name}-client-protocol.h" "${GEN}/${_name}-protocol.c"
        COMMAND "${WAYLAND_SCANNER}" client-header "${_xml}" "${GEN}/${_name}-client-protocol.h"
        COMMAND "${WAYLAND_SCANNER}" private-code "${_xml}" "${GEN}/${_name}-protocol.c"
        DEPENDS "${_xml}"
        COMMENT "wayland-scanner ${_name}"
        VERBATIM)
    list(APPEND PROTOCOL_SOURCES "${GEN}/${_name}-protocol.c" "${GEN}/${_name}-client-protocol.h")
endforeach()
endif()

set(COMMON
    main.cpp core/png.cpp core/gif.cpp
    render/draw.cpp render/font.cpp render/icons.cpp
    ui/ui.cpp ui/widgets.cpp
    screens/screens.cpp screens/backdrop.cpp screens/titlebar.cpp screens/setup.cpp screens/home.cpp screens/task.cpp
    screens/sheets.cpp screens/game_settings.cpp screens/overlays.cpp screens/gallery.cpp
    model/tasks.cpp model/process.cpp model/disc_check.cpp model/json.cpp
    "${LCS_ROOT}/src/disc/iso_image.cpp"
    "${LCS_ROOT}/src/settings/settings.cpp" "${LCS_ROOT}/src/settings/definitions.cpp" "${LCS_ROOT}/src/settings/key_names.cpp"
    "${GEN}/home_gif.h")
if(WIN32)
    add_executable(LCSLauncher WIN32 ${COMMON}
        platform/platform_win32.cpp render/font_dwrite.cpp render/d3d11/renderer_d3d11.cpp
        model/process_win32.cpp model/system_win32.cpp "${GEN}/ui_hlsl.h" launcher.rc)
    # the resource compiler doesn't report the files it embeds
    set_source_files_properties(launcher.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/launcher.ico;${LCS_ROOT}/src/lcs.manifest;${LCS_ROOT}/VERSION")
    target_include_directories(LCSLauncher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LCS_ROOT}/src" "${GEN}")
    target_link_libraries(LCSLauncher PRIVATE d3d11 dxgi dwrite dwmapi ole32 shell32 uuid winmm advapi32)
    # mingw-w64's headers default to Windows 7
    target_compile_definitions(LCSLauncher PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_options(LCSLauncher PRIVATE -static -municode -Wl,--no-insert-timestamp) # wWinMain; the same file from every build
else()
    add_executable(LCSLauncher ${COMMON}
        platform/platform_linux.cpp platform/linux/x11.cpp platform/linux/wayland.cpp platform/linux/dbus.cpp
        render/font_freetype.cpp render/vulkan/renderer_vulkan.cpp model/process_posix.cpp model/system_linux.cpp
        "${GEN}/ui_vs.spv.h" "${GEN}/ui_ps.spv.h" "${GEN}/launcher_icon.h" ${PROTOCOL_SOURCES})
    target_include_directories(LCSLauncher PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LCS_ROOT}/src" "${GEN}" "${VULKAN_INCLUDE}")
    target_link_libraries(LCSLauncher PRIVATE PkgConfig::LIBS ${CMAKE_DL_LIBS})
endif()
target_compile_options(LCSLauncher PRIVATE -Wall -Wextra -Wno-missing-field-initializers -fvisibility=hidden)
target_link_options(LCSLauncher PRIVATE $<$<CONFIG:Release>:-s> $<$<NOT:$<BOOL:${WIN32}>>:-Wl,--as-needed>)

# for the AppImage (tools/release.py): the C++ runtime linked in, and the few functions whose newest version would ask for a
# new glibc taken in their old one
option(LCS_PORTABLE "A launcher for a release: not put in the repository root; Linux: also starts on older distributions" OFF)
if(LCS_PORTABLE AND NOT WIN32)
    target_sources(LCSLauncher PRIVATE platform/linux/old_glibc.c)
    target_link_options(LCSLauncher PRIVATE -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL
        -Wl,--wrap=fmod,--wrap=fmodf,--wrap=hypotf,--wrap=__isoc23_strtol,--wrap=__isoc23_strtoul
        -Wl,--wrap=__isoc23_sscanf,--wrap=arc4random)
endif()

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${LCS_ROOT}/VERSION")
file(STRINGS "${LCS_ROOT}/VERSION" LCS_VERSION LIMIT_COUNT 1)
if(NOT LCS_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    message(FATAL_ERROR "VERSION must start with major.minor.patch")
endif()
file(CONFIGURE OUTPUT "${GEN}/launcher_version.h" CONTENT "#define LCS_VERSION_TEXT \"${LCS_VERSION}\"
#define LCS_VERSION_MAJOR ${CMAKE_MATCH_1}
#define LCS_VERSION_MINOR ${CMAKE_MATCH_2}
#define LCS_VERSION_PATCH ${CMAKE_MATCH_3}
")
if(NOT LCS_PORTABLE)
    set_target_properties(LCSLauncher PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${LCS_ROOT}")
endif()
