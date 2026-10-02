# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

set(EEBADGE_VERSION_HEADER "${CMAKE_CURRENT_LIST_DIR}/components/ui/include/version.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${EEBADGE_VERSION_HEADER}")
file(STRINGS "${EEBADGE_VERSION_HEADER}" EEBADGE_VERSION_LINE REGEX "^#define EEBADGE_VERSION_STRING ")
string(REGEX MATCH "\"([^\"]+)\"" EEBADGE_VERSION_MATCH "${EEBADGE_VERSION_LINE}")
set(PROJECT_VER "${CMAKE_MATCH_1}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

add_compile_options(-Wno-format -Wno-error=attributes)
project(eebadge)
include("${CMAKE_CURRENT_LIST_DIR}/cmake/tinyrt_idf61_compat.cmake")
