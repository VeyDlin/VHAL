cmake_minimum_required(VERSION 3.20.0)

# The VHAL checkout is four folders up: zephyr/tests/system.
get_filename_component(VHAL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

# The module is found through ZEPHYR_EXTRA_MODULES, and the nRF52840 board through BOARD_ROOT. Both are set before
# find_package(Zephyr), which reads them.
list(APPEND ZEPHYR_EXTRA_MODULES "${VHAL_ROOT}")
list(APPEND BOARD_ROOT "${VHAL_ROOT}/.demo/NRF52840Zephyr")

# The folder of VHALConfig.h, which the module's include paths need.
set(VHAL_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(vhal_system_test)

target_sources(app PRIVATE src/main.cpp)
