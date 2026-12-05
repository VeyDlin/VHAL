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
        BSP
        Application/DemoUSBCdc
    INCLUDES
        BSP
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
        BSP
        Application/DemoUSBCdc
        Application/DemoPsram
    INCLUDES
        BSP
        Application
)

target_compile_definitions(USBCdcPsramF411 PRIVATE VHAL_DEMO_PSRAM VHAL_STM32_F4_SPI)
target_link_options(USBCdcPsramF411 PRIVATE -Wl,--no-warn-rwx-segments)
