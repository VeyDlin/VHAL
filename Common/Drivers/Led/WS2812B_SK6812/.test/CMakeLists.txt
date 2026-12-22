# Host tests of the WS2812B_SK6812 driver: the colour orders and the pixel bounds, the timing of the RMT transport and the two SPI codes
# against the datasheet limits, the SPI encoding, its clock window and its two write paths, and the RMT transport. The fail folder holds
# the snippets that must not compile: a transport without IsBusy, white on a three-byte order, and a code whose pattern ends in 1. The
# wiki check compiles the C++ blocks of the LED page.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery/Adapter/.test/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(
  Fail
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(../../../Memory/Nor/.test/CheckWikiSnippets.cmake ARGS Common/Drivers/Led
  INCLUDES
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
