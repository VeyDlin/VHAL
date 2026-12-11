# The unit tests of the bootloader run against the shim of this folder, which comes first: it replaces VHAL.h with an in-memory flash
# and takes its System functions from the shared VhalSystem.h. Periphery supplies System/System.h. The AES source is linked in: the
# bootloader's encrypted modes call it.
#
# The device simulator of the bootloader CLI uses the same shim (see main.cpp). The CLI's other tests run with npm test in the .tool
# folder. Its end-to-end suite (test/e2e) runs as the Bootloader.tool.e2e test, after npm run sim:build has built the simulator
# (.test/build) with g++.

vhal_test(
  unit/TestAesBootloader.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderFlash.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderProtocol.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderVub.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestSimulatorVub.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestGoldenVectors.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderVubBle.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderVubCommunication.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderVubNrf8001.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Common/Drivers/Radio/nRF8001/.test/shim"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_test(
  unit/TestBootloaderVubCdc.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    ../../Crypto/AES/AES.cpp)

vhal_declared(unit/Test*.cpp unit/TestAesBootloader.cpp unit/TestBootloaderFlash.cpp unit/TestBootloaderProtocol.cpp unit/TestBootloaderVub.cpp unit/TestSimulatorVub.cpp unit/TestGoldenVectors.cpp unit/TestBootloaderVubBle.cpp unit/TestBootloaderVubCommunication.cpp unit/TestBootloaderVubNrf8001.cpp unit/TestBootloaderVubCdc.cpp)

vhal_size(size/Size.cmake FORBID abort "__throw_*")

vhal_tool_test(../.tool)

vhal_tool_test(../.tool NAME e2e SCRIPT test:e2e PREPARE sim:build)
