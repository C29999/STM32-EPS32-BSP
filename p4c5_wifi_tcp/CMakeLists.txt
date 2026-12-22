cmake_minimum_required(VERSION 3.22)

set(DUAL_MCU_DIR "${CMAKE_CURRENT_LIST_DIR}/.." CACHE PATH
    "Shared F407/P4 protocol and P4 CAN driver")
list(APPEND EXTRA_COMPONENT_DIRS "${DUAL_MCU_DIR}/common"
                                 "${DUAL_MCU_DIR}/p4_espidf/components/bsp")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4c5_wifi_tcp)
