# Packages, made with cpack after a Release build:
#
#   cmake --build build --config Release
#   cpack --config build/CPackConfig.cmake -C Release      (in the build folder: cpack -C Release)
#
# In build/packages:
#   Windows  escher-<version>-win64.exe, an installer (needs NSIS, https://nsis.sourceforge.io),
#            and escher-<version>-win64.zip, the app and the tool to unpack anywhere
#   macOS    escher-<version>-Darwin.zip, the app and the tool
#   Linux    escher-<version>-Linux.tar.gz, everything
#
# The installer offers three parts: the desktop app (always), the command-line
# tool, and the files for programmers (library, headers, CMake package).

set(CPACK_PACKAGE_NAME "Escher")
set(CPACK_PACKAGE_VENDOR "Escher")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Escher: neural digital voice for VHF and UHF FM")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Escher")
set(CPACK_RESOURCE_FILE_LICENSE ${PROJECT_SOURCE_DIR}/LICENSE)
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_OUTPUT_FILE_PREFIX packages)
if(NOT WIN32)
    set(ESCHER_PACKAGE_SYSTEM ${CMAKE_SYSTEM_NAME})      # Darwin, Linux
elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(ESCHER_PACKAGE_SYSTEM win64)
else()
    set(ESCHER_PACKAGE_SYSTEM win32)
endif()
set(CPACK_PACKAGE_FILE_NAME escher-${PROJECT_VERSION}-${ESCHER_PACKAGE_SYSTEM})

# Start menu entry (and, if chosen, a desktop shortcut) for the desktop app.
if(ESCHER_BUILD_DESKTOP AND NOT APPLE)
    set(CPACK_PACKAGE_EXECUTABLES escher-desktop "Escher")
    set(CPACK_CREATE_DESKTOP_LINKS escher-desktop)
endif()

# ---------------------------------------------------------------- components
set(CPACK_COMPONENTS_ALL)
if(ESCHER_BUILD_DESKTOP)
    list(APPEND CPACK_COMPONENTS_ALL desktop)
endif()
if(ESCHER_BUILD_CLI)
    list(APPEND CPACK_COMPONENTS_ALL cli)
endif()
if(ESCHER_INSTALL)
    list(APPEND CPACK_COMPONENTS_ALL dev)
endif()

# Archives are one folder; the installer lets you choose. The zip leaves out the
# files for programmers (cpack_options.cmake).
set(CPACK_ARCHIVE_COMPONENT_INSTALL OFF)
set(CPACK_PROJECT_CONFIG_FILE ${PROJECT_SOURCE_DIR}/cmake/cpack_options.cmake)

if(WIN32)
    set(CPACK_GENERATOR NSIS ZIP)

    set(CPACK_NSIS_PACKAGE_NAME "Escher ${PROJECT_VERSION}")
    set(CPACK_NSIS_DISPLAY_NAME "Escher ${PROJECT_VERSION}")
    set(CPACK_NSIS_MUI_ICON ${PROJECT_SOURCE_DIR}/desktop/escher.ico)
    set(CPACK_NSIS_MUI_UNIICON ${PROJECT_SOURCE_DIR}/desktop/escher.ico)
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\escher-desktop.exe")   # the icon in Apps & features
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY bin)
    set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)   # a new version replaces the old one
    set(CPACK_NSIS_MODIFY_PATH ON)                       # offers to put bin\ on PATH, for escher.exe
    set(CPACK_NSIS_MANIFEST_DPI_AWARE ON)                # a sharp installer on high-DPI screens
    set(CPACK_NSIS_BRANDING_TEXT "Escher ${PROJECT_VERSION}")
    # The Start menu gets "Escher" and "Uninstall". No "run Escher" on the last page:
    # started from the installer, the app would run elevated, and Windows does not
    # let files be dropped on an elevated window.
elseif(APPLE)
    set(CPACK_GENERATOR ZIP)
else()
    set(CPACK_GENERATOR TGZ)
endif()

include(CPack)

cpack_add_component(desktop
    DISPLAY_NAME "Escher desktop app"
    DESCRIPTION "Hear Escher against ordinary FM through a simulated radio link, with the weights, fonts and voices."
    REQUIRED)
cpack_add_component(cli
    DISPLAY_NAME "Command-line tool"
    DESCRIPTION "escher.exe: transmit and receive files (tx, rx, rxaudio). See docs/command_line.md.")
cpack_add_component(dev
    DISPLAY_NAME "Files for programmers"
    DESCRIPTION "The C library, headers, CMake package (find_package(escher)) and pkg-config file. See docs/library.md."
    DISABLED)
