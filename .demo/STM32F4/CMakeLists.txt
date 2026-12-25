cmake_minimum_required(VERSION 3.22)

# --- Project ---
# The output is USBCdcF411.elf and .bin in the build folder.
set(VHAL_PROJECT_NAME USBCdcF411)

project(${VHAL_PROJECT_NAME} LANGUAGES C CXX ASM)

# --- VHAL ---
# This folder is .demo/STM32F4, so VHAL is two levels up.
get_filename_component(VHAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(VHAL_PORT STM32)
set(VHAL_SERIES F4)

# --- Chip ---
# 512 KB flash and 128 KB SRAM. The startup and system files are the F4 vendor package's.
set(VHAL_LINKER_SCRIPT STM32F411XE_FLASH.ld)
set(VHAL_STARTUP startup_stm32f411xe.s)
set(VHAL_SYSTEM  system_stm32f4xx.c)

# --- Defines ---
add_compile_definitions(
    STM32F411xE
    USE_FULL_LL_DRIVER
    HSE_VALUE=25000000
    HSE_STARTUP_TIMEOUT=100
    LSE_STARTUP_TIMEOUT=5000
    LSE_VALUE=32768
    HSI_VALUE=16000000
    LSI_VALUE=32000
    VDD_VALUE=3300
)

# --- CPU flags: Cortex-M4 with the single-precision FPU ---
set(VHAL_CPU_FLAGS "-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb")

include(${VHAL_DIR}/vhal.cmake)

# --- Target ---
# The default demo: the console with the led, key, uptime and id commands. Application/ is the include root of the demo's headers.
vhal_target(${PROJECT_NAME}
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUsbCdc
    INCLUDES
        Bsp
        Application
)

# The data section is loaded from flash into RAM (AT> FLASH), which newer binutils report as an RWX load segment. The layout
# is the usual one for STM32 scripts and is correct, so the warning is silenced here.
target_link_options(${PROJECT_NAME} PRIVATE -Wl,--no-warn-rwx-segments)

# --- PSRAM test target ---
# The same console with the psram command added. It is a separate target, so the default demo does not compile the PSRAM code or
# change its commands. The command uses SPI1 on PA4 (chip select), PA5 (SCK), PA6 (MISO) and PA7 (MOSI).
vhal_target(USBCdcPsramF411
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUsbCdc
        Application/DemoPsram
    INCLUDES
        Bsp
        Application
)

target_compile_definitions(USBCdcPsramF411 PRIVATE VHAL_DEMO_PSRAM VHAL_STM32_F4_SPI)
target_link_options(USBCdcPsramF411 PRIVATE -Wl,--no-warn-rwx-segments)

# --- Internal flash test target ---
# The same console with the flash command added: an erase, a program and a read back on sectors 5 to 7. Prepared, not run on a board
# yet. The FLASH region of STM32F411XE_FLASH.ld is 512K from 0x08000000 and does not stop the code at sector 4, so the image has to be
# checked to end at or below 0x08020000 before this target is flashed.
vhal_target(USBCdcFlashF411
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUsbCdc
        Application/DemoFlash
    INCLUDES
        Bsp
        Application
)

target_compile_definitions(USBCdcFlashF411 PRIVATE VHAL_DEMO_FLASH)
target_link_options(USBCdcFlashF411 PRIVATE -Wl,--no-warn-rwx-segments)

# --- VUB PSRAM target ---
# The VUB demo on the PSRAM: a CDC-ACM console (status) and a vendor bulk interface with WinUSB, which runs the VUB requests stack. Its
# Upload writes the PSRAM from offset 0 and its Download reads it back, so vubcheck (--link bulk --target f411) runs the round trip. The
# device IDs are in the USB tool folder (DemoProducts.h), which vubcheck also reads, so that folder is an include root of this target.
get_filename_component(TOOL_COMMON_DIR "${VHAL_DIR}/Common/Protocols/Usb/.tool/common" ABSOLUTE)
vhal_target(VubPsramF411
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoVubPsram
    INCLUDES
        Bsp
        Application
        ${TOOL_COMMON_DIR}
)

target_compile_definitions(VubPsramF411 PRIVATE VHAL_DEMO_VUB_PSRAM VHAL_STM32_F4_SPI VHAL_STM32_F4_DMA)
target_link_options(VubPsramF411 PRIVATE -Wl,--no-warn-rwx-segments)

# --- USB network target (FreeRTOS) ---
# A CDC-NCM network adapter for the PC with the TCP/IP stack in a FreeRTOS thread: a web page and a status page on port 80, the echo, discard
# and character streams on ports 7, 9 and 19. The demo is shared by the boards: its code is in .demo/Shared/UsbNetwork, and this folder gives
# the chip's part (Board.h, the ADC random source, the kernel's configuration and hooks). FreeRTOS is for this target only. vhal_freertos() sets
# the kernel's sources for this folder, and the FREERTOS keyword adds them to this target; the other targets do not compile or link it. The
# target's own FreeRTOSConfig.h and VHALConfig.h are in Application/DemoUsbNetwork/Config, which is the first include folder, so they take the
# place of the Bsp's VHALConfig.h here.
# The demo's own sources are built with -Werror; -fstack-usage writes a .su file per object for the stack estimate.
vhal_freertos(PORT ARM_CM4F HEAP none)

get_filename_component(USB_NETWORK_SHARED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Shared" ABSOLUTE)

vhal_target(UsbNetworkF411 FREERTOS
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

file(GLOB_RECURSE USB_NETWORK_OWN_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/Application/DemoUsbNetwork/*.cpp ${USB_NETWORK_SHARED_DIR}/UsbNetwork/*.cpp)
set_source_files_properties(${USB_NETWORK_OWN_SOURCES} PROPERTIES COMPILE_OPTIONS "-Werror")

target_compile_definitions(UsbNetworkF411 PRIVATE VHAL_DEMO_USB_NETWORK VHAL_STM32_F4_ADC)
target_compile_options(UsbNetworkF411 PRIVATE -fstack-usage)
target_link_options(UsbNetworkF411 PRIVATE -Wl,--no-warn-rwx-segments)
