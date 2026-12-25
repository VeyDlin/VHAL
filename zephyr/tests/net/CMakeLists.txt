cmake_minimum_required(VERSION 3.20.0)

# The VHAL checkout is three folders up: zephyr/tests/net.
get_filename_component(VHAL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

# The module is found through ZEPHYR_EXTRA_MODULES. The suite runs on native_sim only, so no board folder is added.
list(APPEND ZEPHYR_EXTRA_MODULES "${VHAL_ROOT}")

# The folder of VHALConfig.h, which the module's include paths need.
set(VHAL_CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(vhal_net_test)

target_sources(app PRIVATE src/main.cpp)
