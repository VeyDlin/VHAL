# Host tests of the RTT channel: the up buffer wraps, trims and skips at full, the down buffer reads wrap, the id is written after the
# descriptors, and a simulated host reader advances readOffset. Every test is described above its vhal_test. The expected bytes are the
# literal texts of the tests.

vhal_declared(Test*.cpp
  TestRttChannel.cpp)

vhal_headers(
  "${VHAL_ROOT}/Common/Protocols/Rtt/RttChannel.h"
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")

vhal_test(TestRttChannel.cpp
  INCLUDES
    "${VHAL_ROOT}/Common"
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery")
