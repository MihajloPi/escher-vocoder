# Escher: the C library, the command-line tool and the desktop app.
#
#   cmake -B build
#   cmake --build build --config Release
#   ctest --test-dir build -C Release
#
# Options (defaults when this is the top project / when it is a dependency):
#   ESCHER_BUILD_CLI      the `escher` command-line tool (ON / OFF)
#   ESCHER_BUILD_DESKTOP  the desktop app; fetches GLFW, Dear ImGui and miniaudio (ON / OFF)
#   ESCHER_SHARED         also build the library as a shared library, escher_sim (OFF)
#   ESCHER_INSTALL        install the library, headers, weights and CMake package (ON / OFF)
#
# As a dependency (add_subdirectory or FetchContent) it only builds the library:
#   target_link_libraries(my_program PRIVATE escher::escher)
# and ESCHER_WEIGHTS_FILE is the path of the weights. See docs/library.md.
# CMake 3.20 or later (ctest --test-dir, the CPack settings for the installer).
# Tested with 3.20 and 4.5.
cmake_minimum_required(VERSION 3.20)
# Downloaded files get the time they were unpacked (3.24 and later), so that a new
# download rebuilds what depends on it.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
project(escher VERSION 0.1.5 LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(ESCHER_TOP ON)
else()
    set(ESCHER_TOP OFF)
endif()

option(ESCHER_BUILD_CLI "Build the escher command-line tool" ${ESCHER_TOP})
option(ESCHER_BUILD_DESKTOP "Build the desktop app (downloads GLFW, Dear ImGui, miniaudio)" ${ESCHER_TOP})
option(ESCHER_SHARED "Also build the library as a shared library (escher_sim)" OFF)
option(ESCHER_INSTALL "Install the library, headers, weights and CMake package" ${ESCHER_TOP})

if(ESCHER_TOP)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
    foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
        string(TOUPPER ${cfg} CFG)
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CFG} ${PROJECT_BINARY_DIR})
    endforeach()
endif()

include(GNUInstallDirs)

set(ESCHER_WEIGHTS ${PROJECT_SOURCE_DIR}/weights/escher.bin)
# For the project that uses this one: where the weights are.
set(ESCHER_WEIGHTS_FILE ${ESCHER_WEIGHTS} CACHE INTERNAL "Escher's weights file")

# ---------------------------------------------------------------- library
# Only escher.c is compiled; it includes rx.inc, audio.inc and ident.inc.
set(ESCHER_SOURCES src/escher.c)
set(ESCHER_INCS include/escher.h src/rx.inc src/audio.inc src/ident.inc)
set_source_files_properties(src/escher.c PROPERTIES OBJECT_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/rx.inc;${PROJECT_SOURCE_DIR}/src/audio.inc;${PROJECT_SOURCE_DIR}/src/ident.inc")

# The networks are several times slower without optimisation, so the library
# is always built optimised, in Debug builds too.
if(MSVC)
    # MSVC's run-time checks (/RTC1, in Debug) cannot be combined with /O2. They
    # are left out of the C code of this project; C++ keeps them.
    foreach(v CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELWITHDEBINFO)
        string(REGEX REPLACE "/RTC[1csu]+" "" ${v} "${${v}}")
    endforeach()
endif()
function(escher_optimise target)
    set_target_properties(${target} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
    if(MSVC)
        target_compile_definitions(${target} PRIVATE restrict=__restrict _CRT_SECURE_NO_WARNINGS)
        target_compile_options(${target} PRIVATE /fp:fast /O2 /Ob2)
    else()
        target_compile_options(${target} PRIVATE -O3 -ffast-math -Wall -Wextra)
    endif()
endfunction()

# The maths library, by name, so that the installed package does not carry
# this machine's path to it.
find_library(MATH_LIBRARY m)
function(escher_link_math target scope)
    if(MATH_LIBRARY)
        target_link_libraries(${target} ${scope} m)
    endif()
endfunction()

set(ESCHER_INCLUDE $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

add_library(escher STATIC ${ESCHER_SOURCES} ${ESCHER_INCS})
add_library(escher::escher ALIAS escher)
target_include_directories(escher PUBLIC ${ESCHER_INCLUDE})
set_target_properties(escher PROPERTIES PUBLIC_HEADER include/escher.h POSITION_INDEPENDENT_CODE ON)
escher_optimise(escher)
escher_link_math(escher PUBLIC)

# The simulated radio link and ordinary FM, for the desktop app and the tools.
add_library(radiosim STATIC src/radiosim.c include/radiosim.h)
add_library(escher::radiosim ALIAS radiosim)
target_include_directories(radiosim PUBLIC ${ESCHER_INCLUDE})
set_target_properties(radiosim PROPERTIES PUBLIC_HEADER include/radiosim.h POSITION_INDEPENDENT_CODE ON)
escher_optimise(radiosim)
escher_link_math(radiosim PUBLIC)

if(ESCHER_SHARED)
    # One shared library with both, for other languages (Python's ctypes and the
    # like) and for scripts/make_demo.py and scripts/quality.py.
    add_library(escher_shared SHARED src/escher.c src/radiosim.c)
    add_library(escher::escher_sim ALIAS escher_shared)
    target_include_directories(escher_shared PUBLIC ${ESCHER_INCLUDE})
    set_target_properties(escher_shared PROPERTIES OUTPUT_NAME escher_sim EXPORT_NAME escher_sim
        WINDOWS_EXPORT_ALL_SYMBOLS ON VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR})
    escher_optimise(escher_shared)
    escher_link_math(escher_shared PRIVATE)
endif()

# ------------------------------------------------------------------ install
# lib/, include/escher.h and radiosim.h, share/escher/escher.bin, a CMake
# package (find_package(escher)) and a pkg-config file (escher.pc).
if(ESCHER_INSTALL)
    include(CMakePackageConfigHelpers)
    set(ESCHER_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/escher)
    set(targets escher radiosim)
    if(ESCHER_SHARED)
        list(APPEND targets escher_shared)
    endif()
    install(TARGETS ${targets} EXPORT escherTargets COMPONENT dev
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        PUBLIC_HEADER DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT escherTargets NAMESPACE escher:: DESTINATION ${ESCHER_CMAKE_DIR} COMPONENT dev)
    install(FILES ${ESCHER_WEIGHTS} DESTINATION ${CMAKE_INSTALL_DATADIR}/escher COMPONENT dev)
    configure_package_config_file(cmake/escherConfig.cmake.in
        ${PROJECT_BINARY_DIR}/escherConfig.cmake INSTALL_DESTINATION ${ESCHER_CMAKE_DIR}
        PATH_VARS CMAKE_INSTALL_DATADIR)
    # The API may change between 0.x minor versions: only 0.1.x is compatible.
    # (Who can talk to whom is the signal number of the weights, not this.)
    write_basic_package_version_file(${PROJECT_BINARY_DIR}/escherConfigVersion.cmake
        COMPATIBILITY SameMinorVersion)
    install(FILES ${PROJECT_BINARY_DIR}/escherConfig.cmake ${PROJECT_BINARY_DIR}/escherConfigVersion.cmake
        DESTINATION ${ESCHER_CMAKE_DIR} COMPONENT dev)
    if(MATH_LIBRARY)
        set(ESCHER_PC_LIBS "-lm")
    endif()
    # The prefix is found from where escher.pc is, so that it is right wherever
    # the package is installed (--prefix) or moved to.
    set(ESCHER_PC_PREFIX "\${pcfiledir}")
    string(REPLACE "/" ";" parts "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
    foreach(part IN LISTS parts)
        string(APPEND ESCHER_PC_PREFIX "/..")
    endforeach()
    configure_file(cmake/escher.pc.in ${PROJECT_BINARY_DIR}/escher.pc @ONLY)
    install(FILES ${PROJECT_BINARY_DIR}/escher.pc DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig COMPONENT dev)
endif()

# --------------------------------------------------------------------- CLI
if(ESCHER_BUILD_CLI)
    add_executable(escher_cli src/escher_cli.c)
    set_target_properties(escher_cli PROPERTIES OUTPUT_NAME escher)
    escher_optimise(escher_cli)
    target_link_libraries(escher_cli PRIVATE escher)
    install(TARGETS escher_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT cli)
endif()

# ----------------------------------------------------------------- desktop
if(ESCHER_BUILD_DESKTOP)
    add_subdirectory(desktop_app)
endif()

if(ESCHER_TOP)
    include(CTest)
    include(cmake/packaging.cmake)       # cpack: Windows installer, zip and tar.gz
endif()
if(ESCHER_TOP AND BUILD_TESTING AND ESCHER_BUILD_DESKTOP)
    # Ten seconds of a voice through the whole chain, without a window or a
    # sound card: the receiver must lock and read the callsign.
    add_test(NAME selftest COMMAND escher_desktop --selftest)
endif()
