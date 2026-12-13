# Compile checks of the nRF52 UART and I2C adapter headers. They include the nRF52840 MDK and the CMSIS core, which the host compiler cannot
# read (the core needs the ARM header of the intrinsics), so the check runs with the ARM compiler. It needs the Drivers submodules of this
# port: without them, or without an ARM compiler of GCC 14 or newer, the check prints VHAL_SKIP and passes.

vhal_check(CheckNordicHeaders.cmake)
