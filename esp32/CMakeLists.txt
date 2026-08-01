# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Keep components declarative for the architecture gate while preserving the
# upstream CSV-as-source-of-truth i18n workflow.  The generated files must
# exist before ESP-IDF expands the ui component registration, so generation
# belongs at project configuration scope instead of components/ui/CMakeLists.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(UI_I18N_DIR "${CMAKE_CURRENT_SOURCE_DIR}/components/ui")
set(UI_I18N_CSV "${UI_I18N_DIR}/i18n/strings.csv")
set(UI_I18N_GEN_SCRIPT "${UI_I18N_DIR}/i18n/gen_i18n.py")
set(UI_I18N_GEN_DIR "${UI_I18N_DIR}/common")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${UI_I18N_CSV}"
    "${UI_I18N_GEN_SCRIPT}")
execute_process(
    COMMAND "${Python3_EXECUTABLE}" "${UI_I18N_GEN_SCRIPT}"
            "${UI_I18N_CSV}" "${UI_I18N_GEN_DIR}"
    RESULT_VARIABLE UI_I18N_GEN_RESULT)
if(NOT UI_I18N_GEN_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to generate UI i18n sources")
endif()

add_compile_options(-Wno-format -Wno-error=attributes)
project(eebadge)
