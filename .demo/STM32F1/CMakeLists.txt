cmake_minimum_required(VERSION 3.22)

# --- Project ---
# The output is UartConsoleF103.elf and .bin in the build folder.
set(VHAL_PROJECT_NAME UartConsoleF103)

project(${VHAL_PROJECT_NAME} LANGUAGES C CXX ASM)

# --- VHAL ---
# This folder is .demo/STM32F1, so VHAL is two levels up.
get_filename_component(VHAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(VHAL_PORT STM32)
set(VHAL_SERIES F1)

# --- Chip ---
# 64 KB flash and 20 KB SRAM (medium density, STM32F103x8/xB). The startup and system files are the F1 vendor package's.
set(VHAL_LINKER_SCRIPT STM32F103C8_FLASH.ld)
set(VHAL_STARTUP startup_stm32f103xb.s)
set(VHAL_SYSTEM  system_stm32f1xx.c)

# --- Defines ---
add_compile_definitions(
    STM32F103xB
    USE_FULL_LL_DRIVER
    HSE_VALUE=8000000
    HSE_STARTUP_TIMEOUT=100
    LSE_STARTUP_TIMEOUT=5000
    LSE_VALUE=32768
    HSI_VALUE=8000000
    LSI_VALUE=40000
    VDD_VALUE=3300
)

# --- CPU flags: Cortex-M3, no FPU ---
set(VHAL_CPU_FLAGS "-mcpu=cortex-m3 -mthumb")

# --- Debug optimization ---
# At -O0 the Debug image is 73 KB and does not fit the 64 KB flash. -Og keeps the code debuggable and fits at about 28 KB.
set(CMAKE_C_FLAGS_DEBUG "-Og -g")
set(CMAKE_CXX_FLAGS_DEBUG "-Og -g")

include(${VHAL_DIR}/vhal.cmake)

# --- Target ---
# The console on USART1 with the led, uptime and id commands. Application/ is the include root of the demo's headers.
vhal_target(${PROJECT_NAME}
    SOURCES
        main.cpp
        Bsp
        Application/Application.cpp
        Application/DemoUartConsole
    INCLUDES
        Bsp
        Application
)

# The data section is loaded from flash into RAM (AT> FLASH), which newer binutils report as an RWX load segment. The layout
# is the usual one for STM32 scripts and is correct, so the warning is silenced here.
target_link_options(${PROJECT_NAME} PRIVATE -Wl,--no-warn-rwx-segments)
