cmake_minimum_required(VERSION 3.20.0)

# Use this demo in the VHAL checkout: the checkout is two folders up from .demo/NRF52840Zephyr.
if(NOT DEFINED VHAL_DIR)
	get_filename_component(VHAL_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
endif()
if(NOT EXISTS "${VHAL_DIR}/Periphery/VHAL.h")
	message(FATAL_ERROR "Set VHAL_DIR to a VHAL checkout")
endif()

# The board nrf52840_uf2 is found in this folder, and VHAL is found as a module. Both are set before find_package(Zephyr),
# which reads them.
list(APPEND BOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}")
list(APPEND ZEPHYR_EXTRA_MODULES "${VHAL_DIR}")

# The folder of VHALConfig.h, which the module's include paths need.
set(VHAL_CONFIG_DIR "${CMAKE_CURRENT_LIST_DIR}/Bsp")

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(VHALZephyrDemo)

target_sources(app PRIVATE
	main.cpp
	Bsp/Bsp.cpp
	Application/Application.cpp
)

target_include_directories(app PRIVATE
	Bsp
	Application
)

# The BLE loop check replaces the thread demo when its option is set (Kconfig, ble-loop.conf). Its shared code is in .demo/Shared.
if(CONFIG_VHAL_DEMO_BLE_LOOP)
	target_sources(app PRIVATE
		Application/DemoBleLoop/DemoBleLoop.cpp
		../Shared/BleLoop/BleLoopCentral.cpp
		../Shared/BleLoop/BleLoopCentralCases.cpp
		../Shared/BleLoop/BleLoopPeripheral.cpp
		../Shared/BleLoop/BleLoopSequence.cpp
	)

	target_include_directories(app PRIVATE
		Application/DemoBleLoop
		../Shared/BleLoop
	)
endif()
