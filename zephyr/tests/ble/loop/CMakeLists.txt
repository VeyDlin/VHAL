cmake_minimum_required(VERSION 3.20.0)

# The VHAL checkout is four folders up: zephyr/tests/ble/loop. The module and the demo's board support are found there.
get_filename_component(VHAL_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
list(APPEND ZEPHYR_EXTRA_MODULES "${VHAL_ROOT}")
set(VHAL_CONFIG_DIR "${VHAL_ROOT}/.demo/NRF52840Zephyr/Bsp")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(VHALBleLoopSuite)

add_subdirectory(${ZEPHYR_BASE}/tests/bsim/babblekit babblekit)
target_link_libraries(app PRIVATE babblekit)

zephyr_include_directories(
	${BSIM_COMPONENTS_PATH}/libUtilv1/src/
	${BSIM_COMPONENTS_PATH}/libPhyComv1/src/
	${VHAL_ROOT}/.demo/Shared/BleLoop
)

target_sources(app PRIVATE
	src/main.cpp
	${VHAL_ROOT}/.demo/Shared/BleLoop/BleLoopCentral.cpp
	${VHAL_ROOT}/.demo/Shared/BleLoop/BleLoopCentralCases.cpp
	${VHAL_ROOT}/.demo/Shared/BleLoop/BleLoopPeripheral.cpp
	${VHAL_ROOT}/.demo/Shared/BleLoop/BleLoopSequence.cpp
	${VHAL_ROOT}/.demo/NRF52840Zephyr/Bsp/Bsp.cpp
)

target_include_directories(app PRIVATE
	${VHAL_ROOT}/.demo/NRF52840Zephyr/Bsp
)
