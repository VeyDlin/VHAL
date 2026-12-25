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
# The I2C slave demo (Application/DemoI2cSlave) is not compiled into this image: its global TWIS object would be built at boot and used by
# nothing. VHAL_I2C_SLAVE selects it, in the NRF52840I2cSlave target below.
vhal_target(${PROJECT_NAME}
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoNor
    INCLUDES
        Bsp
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
get_filename_component(TOOL_COMMON_DIR "${VHAL_DIR}/Common/Protocols/Usb/.tool/common" ABSOLUTE)

# The ring store's shared headers: the SensorRecord of the store demos and the RingStoreDownloadProtocol of the ring store download. The PC tool includes them too.
get_filename_component(RING_STORE_TOOL_COMMON_DIR "${VHAL_DIR}/Common/Utilities/Database/RingStore/.tool/common" ABSOLUTE)

# The SPIM3 clock of the flash in the bench: 8 MHz by default. 16 and 32 MHz rely on the errata 198 workaround of SpiAdapterNRF52.h.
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
        Bsp
        Application/Application.cpp
        Application/DemoUsbBench
    INCLUDES
        Bsp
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

# --- Record store write-rate target ---
# The options of the ring store target. The SPI clock of the flash: 8, 16 or 32 MHz (32 is the default, verified on this board). The
# erase unit of the store: 4 KB sectors of the part, or 64 KB blocks through SpiNorBlockView. The region of the store and its start in bytes.
set(VHAL_RING_STORE_SPIM_MHZ 32 CACHE STRING "SPIM3 clock of the ring store target in MHz: 8, 16 or 32")
set_property(CACHE VHAL_RING_STORE_SPIM_MHZ PROPERTY STRINGS 8 16 32)
if(NOT VHAL_RING_STORE_SPIM_MHZ MATCHES "^(8|16|32)$")
    message(FATAL_ERROR "VHAL_RING_STORE_SPIM_MHZ=${VHAL_RING_STORE_SPIM_MHZ} is not a clock. Choose 8, 16 or 32")
endif()

set(VHAL_RING_STORE_ERASE_KB 64 CACHE STRING "Erase unit of the ring store in KB: 4 (a sector of the part) or 64 (a block through SpiNorBlockView)")
set_property(CACHE VHAL_RING_STORE_ERASE_KB PROPERTY STRINGS 4 64)
if(NOT VHAL_RING_STORE_ERASE_KB MATCHES "^(4|64)$")
    message(FATAL_ERROR "VHAL_RING_STORE_ERASE_KB=${VHAL_RING_STORE_ERASE_KB} is not an erase unit. Choose 4 or 64")
endif()

set(VHAL_RING_STORE_REGION_KB 1024 CACHE STRING "Size of the ring store region in KB, a whole number of erase units")
if(NOT VHAL_RING_STORE_REGION_KB MATCHES "^[0-9]+$")
    message(FATAL_ERROR "VHAL_RING_STORE_REGION_KB=${VHAL_RING_STORE_REGION_KB} is not a number of KB")
endif()

set(VHAL_RING_STORE_REGION_START 0x000000 CACHE STRING "Start of the ring store region in bytes (decimal or 0x hex), a multiple of the erase unit")
if(NOT VHAL_RING_STORE_REGION_START MATCHES "^(0x[0-9A-Fa-f]+|[0-9]+)$")
    message(FATAL_ERROR "VHAL_RING_STORE_REGION_START=${VHAL_RING_STORE_REGION_START} is not a byte address")
endif()

# The ring store target: a bulk write-rate run over the flash, through RingStore. It shares the BSP with the NOR test, and its main loop
# is in the application folder. The image is NRF52840RingStore.elf, .hex and .bin in the build folder.
vhal_target(NRF52840RingStore
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoRingStore
    INCLUDES
        Bsp
        Application
        ${RING_STORE_TOOL_COMMON_DIR}
)

# VHAL_RING_STORE selects the ring store in main.cpp. The options above are the macros of the demo.
target_compile_definitions(NRF52840RingStore PRIVATE
    VHAL_RING_STORE
    VHAL_RING_STORE_SPIM_MHZ=${VHAL_RING_STORE_SPIM_MHZ}
    VHAL_RING_STORE_ERASE_KB=${VHAL_RING_STORE_ERASE_KB}
    VHAL_RING_STORE_REGION_KB=${VHAL_RING_STORE_REGION_KB}
    VHAL_RING_STORE_REGION_START=${VHAL_RING_STORE_REGION_START}
)

target_link_options(NRF52840RingStore PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840RingStore PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- Store download ---
# The ring store of SensorRecord over the 15 MB region of the flash, with a vendor bulk device that fills it and streams the raw region to the
# ringstore PC tool. The identities (DemoProducts.h) and the requests (DownloadProtocol.h) are shared with the tool. The flash runs at 32 MHz.
# The image is NRF52840RingStoreDownload.elf, .hex and .bin in the build folder.
vhal_target(NRF52840RingStoreDownload
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoRingStoreDownload
    INCLUDES
        Bsp
        Application
        ${TOOL_COMMON_DIR}
        ${RING_STORE_TOOL_COMMON_DIR}
)

# VHAL_RING_STORE_DOWNLOAD selects the ring store download in Application.cpp. Its IN packets use the PPI chain of the USB adapter.
target_compile_definitions(NRF52840RingStoreDownload PRIVATE
    VHAL_RING_STORE_DOWNLOAD
    VHAL_NRF52_USBD_PPI_CHAIN
)

target_link_options(NRF52840RingStoreDownload PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840RingStoreDownload PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- Timing self-test ---
# The board self-test of the TIMER, RTC, RNG and watchdog adapters. It prints PASS or FAIL over RTT. No wiring is needed.
# VHAL_TIMING_TEST_WDT adds the watchdog phase: the chip is reset by the watchdog at the end, and the next boot reports it. It is OFF by default,
# because the phase ends in a reset and the self-test then runs only once per boot.
option(VHAL_TIMING_TEST_WDT "Add the watchdog phase to the timing self-test (ends in a watchdog reset)" OFF)

vhal_target(NRF52840TimingTest
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoTimingTest
    INCLUDES
        Bsp
        Application
)

# VHAL_TIMING_TEST selects the self-test in Application.cpp.
target_compile_definitions(NRF52840TimingTest PRIVATE
    VHAL_TIMING_TEST
)

if(VHAL_TIMING_TEST_WDT)
    target_compile_definitions(NRF52840TimingTest PRIVATE VHAL_TIMING_TEST_WDT)
endif()

target_link_options(NRF52840TimingTest PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840TimingTest PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- Analog self-test ---
# The board self-test of the SAADC, the COMP, the NVMC with a KeyValueStore over two pages, and the POWER reset reason and sleep. It prints
# PASS and FAIL lines and a summary over RTT. The image is NRF52840AnalogTest.elf, .hex and .bin in the build folder. The test pins and pages
# are in DemoAnalogTest.cpp.
vhal_target(NRF52840AnalogTest
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoAnalogTest
    INCLUDES
        Bsp
        Application
)

# VHAL_ANALOG_TEST selects the analog self-test in Application.cpp.
target_compile_definitions(NRF52840AnalogTest PRIVATE
    VHAL_ANALOG_TEST
)

target_link_options(NRF52840AnalogTest PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840AnalogTest PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- UART and I2C self-test ---
# The board self-test of the nRF52840 UART (UARTE0, single-wire loopback on one pin) and I2C (TWIM0 master, TWIS1 slave, jumpered pins).
# Its pins are the constant block at the top of DemoUartI2cTest.cpp. The image is NRF52840UartI2cTest.elf, .hex and .bin in the build
# folder.
vhal_target(NRF52840UartI2cTest
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUartI2cTest
    INCLUDES
        Bsp
        Application
)

# VHAL_UART_I2C_TEST selects the self-test in Application.cpp.
target_compile_definitions(NRF52840UartI2cTest PRIVATE
    VHAL_UART_I2C_TEST
)

target_link_options(NRF52840UartI2cTest PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840UartI2cTest PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- I2C slave ---
# The I2C slave of I2cSlaveAdapterNRF52 on TWIS1, with the register map of DemoI2cSlave. Its pins and address are in DemoI2cSlave.cpp.
# The image is NRF52840I2cSlave.elf, .hex and .bin in the build folder.
vhal_target(NRF52840I2cSlave
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoI2cSlave
    INCLUDES
        Bsp
        Application
)

# VHAL_I2C_SLAVE selects the I2C slave in Application.cpp.
target_compile_definitions(NRF52840I2cSlave PRIVATE
    VHAL_I2C_SLAVE
)

target_link_options(NRF52840I2cSlave PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840I2cSlave PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)

# --- USB network (FreeRTOS) ---
# The CDC-NCM network of the STM32F411 demo over the USBD port: a web page and a status page on port 80, the echo, discard and character
# streams on ports 7, 9 and 19. The demo's code is in .demo/Shared/UsbNetwork, and Application/DemoUsbNetwork has the chip's part (Board.h,
# the kernel's configuration and hooks, and the RTT status line). FreeRTOS is for this target only: vhal_freertos() sets the kernel's sources
# for this folder, and the FREERTOS keyword adds them to this target. The image is NRF52840UsbNetwork.elf, .hex and .bin in the build folder.
# It uses no flash and no rail; its pins are the USB connector's. The UICR is not changed: ENABLE_APPROTECT, CONFIG_GPIO_AS_PINRESET and
# CONFIG_NFCT_PINS_AS_GPIOS are not defined here or in the other targets.
vhal_freertos(PORT ARM_CM4F HEAP none)

get_filename_component(USB_NETWORK_SHARED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Shared" ABSOLUTE)

vhal_target(NRF52840UsbNetwork FREERTOS
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUsbNetwork
        ${USB_NETWORK_SHARED_DIR}/UsbNetwork
    INCLUDES
        Application/DemoUsbNetwork/Config
        Application/DemoUsbNetwork
        Bsp
        Application
        ${TOOL_COMMON_DIR}
        ${USB_NETWORK_SHARED_DIR}
)

# The demo's own sources, the shared ones included, are built with -Werror, as the F411 target's are.
file(GLOB_RECURSE USB_NETWORK_OWN_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Application/DemoUsbNetwork/*.cpp ${USB_NETWORK_SHARED_DIR}/UsbNetwork/*.cpp)
set_source_files_properties(${USB_NETWORK_OWN_SOURCES} PROPERTIES COMPILE_OPTIONS "-Werror")

# VHAL_USB_NETWORK selects the network in Application.cpp and keeps the flash and the rail out of Bsp. VHAL_NRF52_USBD_PPI_CHAIN gives the
# USB adapter its IN chain on PPI channel 0, as the ring store download has it.
target_compile_definitions(NRF52840UsbNetwork PRIVATE
    VHAL_USB_NETWORK
    VHAL_NRF52_USBD_PPI_CHAIN
)

target_compile_options(NRF52840UsbNetwork PRIVATE -fstack-usage)
target_link_options(NRF52840UsbNetwork PRIVATE -Wl,--no-warn-rwx-segments)

set_target_properties(NRF52840UsbNetwork PROPERTIES LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/NRF52840_APP.ld)
