# The Escher desktop app: Windows, macOS and Linux.
# Window and drawing: GLFW + Dear ImGui (docking branch) on OpenGL 3. Sound and
# audio files: miniaudio.
# All three are downloaded at configure time. To build offline, point
# FETCHCONTENT_SOURCE_DIR_GLFW, _IMGUI and _MINIAUDIO at unpacked copies.
enable_language(CXX)
include(FetchContent)

option(ESCHER_GLFW_WAYLAND "Linux: build GLFW with Wayland as well as X11 (needs wayland and xkbcommon headers)" OFF)

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND ${ESCHER_GLFW_WAYLAND} CACHE BOOL "" FORCE)

FetchContent_Declare(glfw
    URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip
    URL_HASH SHA256=b5ec004b2712fd08e8861dc271428f048775200a2df719ccf575143ba749a3e9)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9b-docking.tar.gz   # the docking branch
    URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5)
FetchContent_Declare(miniaudio
    URL https://github.com/mackron/miniaudio/archive/refs/tags/0.11.21.tar.gz
    URL_HASH SHA256=6afb5c231613d2fab4f1c668b7243ff9a7d6d78a7f5a2692c133f026fe508506)
FetchContent_MakeAvailable(glfw imgui miniaudio)   # imgui and miniaudio have no CMake build: only unpacked

find_package(OpenGL REQUIRED)
find_package(Threads REQUIRED)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_features(imgui PUBLIC cxx_std_11)
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

set(SOURCES src/main.cpp src/engine.cpp src/platform.cpp src/audio_files.cpp
    include/engine.h include/ring.h include/platform.h include/audio.h)
set(FONTS ${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf ${imgui_SOURCE_DIR}/misc/fonts/Cousine-Regular.ttf)
file(GLOB VOICES ${CMAKE_CURRENT_SOURCE_DIR}/voices/*.wav)
set(RESOURCES ${ESCHER_WEIGHTS} ${FONTS} ${VOICES})

if(WIN32)
    list(APPEND SOURCES escher.rc)              # icon, and the manifest: UTF-8 file names, sharp text on high-DPI screens
endif()

if(APPLE)
    # Escher.app, with everything in Contents/Resources.
    set(ICNS)
    find_program(ICONUTIL iconutil)
    find_program(SIPS sips)
    if(ICONUTIL AND SIPS)
        set(SET ${CMAKE_CURRENT_BINARY_DIR}/AppIcon.iconset)
        set(ICNS ${CMAKE_CURRENT_BINARY_DIR}/AppIcon.icns)
        set(cmds COMMAND ${CMAKE_COMMAND} -E make_directory ${SET})
        foreach(s 16 32 128 256 512)
            math(EXPR s2 "${s} * 2")
            list(APPEND cmds COMMAND ${SIPS} -z ${s} ${s} ${PROJECT_SOURCE_DIR}/docs/icon.png --out ${SET}/icon_${s}x${s}.png
                             COMMAND ${SIPS} -z ${s2} ${s2} ${PROJECT_SOURCE_DIR}/docs/icon.png --out ${SET}/icon_${s}x${s}@2x.png)
        endforeach()
        add_custom_command(OUTPUT ${ICNS} ${cmds} COMMAND ${ICONUTIL} -c icns ${SET} -o ${ICNS}
            DEPENDS ${PROJECT_SOURCE_DIR}/docs/icon.png VERBATIM)
        set_source_files_properties(${ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    endif()
    set_source_files_properties(${ESCHER_WEIGHTS} ${FONTS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_source_files_properties(${VOICES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/voices)
    add_executable(escher_desktop MACOSX_BUNDLE ${SOURCES} ${RESOURCES} ${ICNS})
    set_target_properties(escher_desktop PROPERTIES OUTPUT_NAME EscherDesktop   # not Escher.app: that is the Swift app
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
    target_compile_definitions(escher_desktop PRIVATE GL_SILENCE_DEPRECATION)
    target_link_libraries(escher_desktop PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
else()
    add_executable(escher_desktop WIN32 ${SOURCES})
    set_target_properties(escher_desktop PROPERTIES OUTPUT_NAME escher-desktop)
    # Next to the program, as a build is run from where it lands.
    add_custom_command(TARGET escher_desktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:escher_desktop>/voices
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ESCHER_WEIGHTS} ${FONTS} $<TARGET_FILE_DIR:escher_desktop>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${VOICES} $<TARGET_FILE_DIR:escher_desktop>/voices
        VERBATIM)
endif()

target_compile_features(escher_desktop PRIVATE cxx_std_17)
target_compile_definitions(escher_desktop PRIVATE ESCHER_VERSION="${PROJECT_VERSION}")
target_include_directories(escher_desktop PRIVATE include ${miniaudio_SOURCE_DIR})
target_link_libraries(escher_desktop PRIVATE escher radiosim imgui Threads::Threads ${CMAKE_DL_LIBS})
if(MSVC)
    target_compile_options(escher_desktop PRIVATE /utf-8)
    target_compile_definitions(escher_desktop PRIVATE _CRT_SECURE_NO_WARNINGS)
    # A WIN32 program, but with main() as its entry point.
    target_link_options(escher_desktop PRIVATE /ENTRY:mainCRTStartup /MANIFEST:NO)   # the manifest is in escher.rc
endif()
if(WIN32)
    target_compile_definitions(escher_desktop PRIVATE NOMINMAX)   # windows.h: no min and max macros, they break std::min
    target_link_libraries(escher_desktop PRIVATE comdlg32)
endif()
if(NOT MSVC)
    # miniaudio's implementation is in audio_files.cpp: keep its warnings out of the way.
    set_source_files_properties(src/audio_files.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

# ------------------------------------------------------------------ install
include(GNUInstallDirs)
if(APPLE)
    install(TARGETS escher_desktop BUNDLE DESTINATION . COMPONENT desktop)
elseif(WIN32)
    install(TARGETS escher_desktop RUNTIME DESTINATION bin COMPONENT desktop)
    install(FILES ${ESCHER_WEIGHTS} ${FONTS} DESTINATION bin COMPONENT desktop)
    install(FILES ${VOICES} DESTINATION bin/voices COMPONENT desktop)
else()
    install(TARGETS escher_desktop RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT desktop)
    install(FILES ${ESCHER_WEIGHTS} ${FONTS} DESTINATION ${CMAKE_INSTALL_DATADIR}/escher COMPONENT desktop)
    install(FILES ${VOICES} DESTINATION ${CMAKE_INSTALL_DATADIR}/escher/voices COMPONENT desktop)
    install(FILES escher.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications COMPONENT desktop)
    install(FILES ${PROJECT_SOURCE_DIR}/docs/icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/1024x1024/apps RENAME escher.png COMPONENT desktop)
endif()
