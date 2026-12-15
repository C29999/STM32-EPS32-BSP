# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

# Shared with the F407 firmware. Override with -DDUAL_MCU_COMMON_DIR=... on another host.
set(DUAL_MCU_COMMON_DIR "${CMAKE_CURRENT_LIST_DIR}/../common" CACHE PATH
    "Shared dual-MCU CAN protocol component")
list(APPEND EXTRA_COMPONENT_DIRS "${DUAL_MCU_COMMON_DIR}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# "Trim" the build. Include the minimal set of components, main, and anything it depends on.
idf_build_set_property(MINIMAL_BUILD ON)
project(hello_world)
