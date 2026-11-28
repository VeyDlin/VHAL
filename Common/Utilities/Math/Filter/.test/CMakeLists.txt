# Host tests of the filters: the complementary filter, the low-pass filter, the hysteresis window, the Kalman filter, the second-order
# and first-order sections, the cascade, the median, the moving average, the discretization and the constexpr tangent and exponential.
# The shim replaces the umbrella header VHAL.h and comes first, then Periphery (for the System declaration), then Common.
# RejectAngleRange.cpp must not compile, and the scripted check reads its diagnostic. CheckWikiSnippets.cmake compiles the C++ blocks of
# the Filter wiki pages; the Signal folder runs the same script on its own pages.

vhal_test(
  GLOB Test*.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_check(RejectAngleRange.cmake)

vhal_size(size/Size.cmake)

vhal_check(CheckWikiSnippets.cmake ARGS Filter)

vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_TEST_DIR}/shim"
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
