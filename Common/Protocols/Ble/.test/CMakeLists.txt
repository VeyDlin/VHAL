# Host tests of the BLE helper layer over BleAdapter. The helpers are headers. FakeBleAdapter.h, next to the tests, is the host stand-in
# of the adapter: the tests include it with quotes. The shared shim comes first, so its VHAL.h replaces the umbrella of Periphery.

vhal_test(GLOB Test*.cpp
  EXCEPT TestBleLoop.cpp
  INCLUDES
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

# The BLE loop check of the demos. Its two roles are compiled here from the shared folder of the demos, so that a whole round runs on the
# host over the two fakes, with the faults of the check injected one at a time.
vhal_test(TestBleLoop.cpp THREADS
  SOURCES
    "../../../../.demo/Shared/BleLoop/BleLoopCentral.cpp"
    "../../../../.demo/Shared/BleLoop/BleLoopCentralCases.cpp"
    "../../../../.demo/Shared/BleLoop/BleLoopPeripheral.cpp"
    "../../../../.demo/Shared/BleLoop/BleLoopSequence.cpp"
  INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/config"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
    "../../../../.demo/Shared/BleLoop")
