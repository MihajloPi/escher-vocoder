# Read by cpack for each package it makes (CPACK_PROJECT_CONFIG_FILE).
# The zip is the portable app: the desktop app and the command-line tool. The
# files for programmers (with a second copy of the weights) are left out: on
# Windows they are an option in the installer, elsewhere use cmake --install.
if(CPACK_GENERATOR STREQUAL "ZIP")
    set(CPACK_COMPONENTS_ALL desktop cli)
    set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)              # only those components...
    set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE) # ...in one zip
    set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)  # in a folder escher-<version>-<system>
endif()
