# Host tests of Latch: the rules of Set and Take, the critical-section form that a Cortex-M0+ builds, and a second thread that sets the
# latch in the place of an interrupt. The shim folder replaces the umbrella header VHAL.h and comes first, then Periphery, then Common.

vhal_test(
  TestLatch.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -pthread
  LIBS -pthread
  THREADS)
