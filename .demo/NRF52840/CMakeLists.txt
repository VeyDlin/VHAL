cmake_minimum_required(VERSION 3.22)

# --- Project ---
# The output is NRF52840Nor.elf, .hex and .bin in the build folder. The .hex is for `program ... verify` (no reset in the script).
set(VHAL_PROJECT_NAME NRF52840Nor)

project(${VHAL_PROJECT_NAME} LANGUAGES C CXX ASM)

# --- VHAL ---
# This folder is .demo/NRF52840, so VHAL is two levels up.
get_filename_component(VHAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(VHAL_PORT Nordic)
set(VHAL_SERIES NRF52)

# --- Chip ---
# The nRF52840: 1 MB flash and 256 KB RAM. The application region is 0x26000 to 0xED000, and the MBR and the bootloader stay below it.
# The MDK folder of the chip is bsp/stable/mdk/nrf52/nrf52840 of the nrfx checkout (VHAL_NRFX_DIR, a cache variable of vhal.cmake).
set(VHAL_NRF_CHIP nrf52840)
set(VHAL_LINKER_SCRIPT NRF52840_APP.ld)

# --- Defines ---
# The chip macro selects the device header. The UICR-writing options (ENABLE_APPROTECT, CONFIG_GPIO_AS_PINRESET,
# CONFIG_NFCT_PINS_AS_GPIOS) are not defined: this image must not change the UICR of the chip.
add_compile_definitions(
    NRF52840_XXAA
)

# The MDK startup reads these: a stack of 8 KB, no heap, and the clear of .bss in the startup itself.
add_compile_definitions(
    __STARTUP_CLEAR_BSS
    __STACK_SIZE=8192
    __HEAP_SIZE=0
)

# --- CPU flags: Cortex-M4 with the single-precision FPU ---
set(VHAL_CPU_FLAGS "-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb")

include(${VHAL_DIR}/vhal.cmake)

# The demo is built with -Wextra as well as the -Wall that vhal.cmake sets.
add_compile_options(-Wextra)

# --- Target ---
# The NOR test over RTT: the flash is the W25Q128JV of the module, on SPIM3.
vhal_target(${PROJECT_NAME}
    SOURCES
        main.cpp
        BSP
        Application/DemoNor
    INCLUDES
        BSP
        Application
)

# The data section is loaded from flash into RAM (AT> FLASH), which newer binutils report as an RWX load segment. The layout is the usual
# one for these scripts and is correct, so the warning is silenced here, as the STM32 demos do.
target_link_options(${PROJECT_NAME} PRIVATE -Wl,--no-warn-rwx-segments)

# A change to the linker script relinks the image. Without this, the generator does not relink when only the script changes.
set_target_properties(${PROJECT_NAME} PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- USB bench ---
# The demo identities (DemoProducts.h) and the benchmark protocol (BenchProtocol.h) are shared with the PC tools, so they stay in the USB tool
# folder and the bench includes them from there.
get_filename_component(TOOL_COMMON_DIR "${VHAL_DIR}/Common/Protocols/USB/.tool/common" ABSOLUTE)

# The SPIM3 clock of the flash in the bench: 8 MHz by default. 16 and 32 MHz rely on the errata 198 workaround of SPIAdapterNRF52.h.
set(VHAL_BENCH_SPIM_MHZ 8 CACHE STRING "SPIM3 clock of the USB bench in MHz: 8, 16 or 32")
set_property(CACHE VHAL_BENCH_SPIM_MHZ PROPERTY STRINGS 8 16 32)
if(NOT VHAL_BENCH_SPIM_MHZ MATCHES "^(8|16|32)$")
    message(FATAL_ERROR "VHAL_BENCH_SPIM_MHZ=${VHAL_BENCH_SPIM_MHZ} is not a clock. Choose 8, 16 or 32")
endif()

# The USB bench: a bulk device that the usbbench host tool drives. It shares the BSP with the NOR test, and it has its own main loop in the
# application folder. The image is NRF52840UsbBench.elf, .hex and .bin in the build folder.
vhal_target(NRF52840UsbBench
    SOURCES
        main.cpp
        BSP
        Application/DemoUsbBench
    INCLUDES
        BSP
        Application
        ${TOOL_COMMON_DIR}
)

# VHAL_BENCH_USB selects the bench in main.cpp. The SPIM3 clock is the option above.
target_compile_definitions(NRF52840UsbBench PRIVATE
    VHAL_BENCH_USB
    VHAL_BENCH_SPIM_MHZ=${VHAL_BENCH_SPIM_MHZ}
)

target_link_options(NRF52840UsbBench PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840UsbBench PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)
