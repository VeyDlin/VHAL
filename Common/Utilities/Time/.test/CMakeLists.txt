# Host tests of the tick helpers and of WaitFor. The header of the tick helpers is checked alone, as its consumers include it.
# BuilderErrors holds the calls that mix a uint64 with another type, which do not compile. TestWaitFor takes the shim, which replaces
# the umbrella header VHAL.h, and comes first, then Periphery, then Common.

vhal_test(
  TestTicks.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_test(
  TestTicksReadme.cpp
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_test(
  TestWaitFor.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_fail(BuilderErrors INCLUDES "${VHAL_ROOT}/Common")

vhal_headers(
  "${VHAL_ROOT}/Common/Utilities/Time/Ticks.h"
  INCLUDES
    "${VHAL_ROOT}/Common")

vhal_declared(Test*.cpp TestTicks.cpp TestTicksReadme.cpp TestWaitFor.cpp)
