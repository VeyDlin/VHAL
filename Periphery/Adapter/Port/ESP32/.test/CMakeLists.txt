# Host tests of the ESP32 adapters. The ESP-IDF headers are replaced by the stubs in shim, so the port headers compile without the SDK.
# The include roots are this folder's shim, the adapter shim, the STM32 shim of the host clock (the USB device tests use it), Periphery
# and Common. The tests are optimised and use threads.

vhal_test(GLOB Test*.cpp EXCEPT TestI2cMasterAsync.cpp TestI2cSlave.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -O2 -pthread
  LIBS pthread)

# The two I2C tests that start threads: the completion of a transfer and the replay of the slave, each from a thread of its own.
vhal_test(TestI2cMasterAsync.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -O2 -pthread
  LIBS pthread
  THREADS)

vhal_test(TestI2cSlave.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery/Adapter/Port/STM32/Common/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -O2 -pthread
  LIBS pthread
  THREADS)

vhal_check(../../../../../Common/Drivers/Memory/Nor/.test/CheckWikiSnippets.cmake
  ARGS Periphery/Adapter/Port/ESP32/Adapter/RmtAdapter.md
  INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/shim")
