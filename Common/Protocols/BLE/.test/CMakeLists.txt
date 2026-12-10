# Host tests of the BLE helper layer over BLEAdapter. The helpers are headers. FakeBLEAdapter.h, next to the tests, is the host stand-in
# of the adapter: the tests include it with quotes. The shared shim comes first, so its VHAL.h replaces the umbrella of Periphery.

vhal_test(GLOB Test*.cpp
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
