# Host tests of the adapter base classes. The tests are optimised: a state the optimiser keeps in a register makes Await time out
# instead of seeing the write of the interrupt, and TestAwaitEndedByAnotherThread fails. The shim folder replaces the umbrella header
# VHAL.h and comes first, then Periphery, then Common.

vhal_test(GLOB Test*.cpp EXCEPT TestI2cAdapter.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -O2 -pthread
  LIBS pthread)

# The I2C test starts a thread that stands in for the interrupt.
vhal_test(TestI2cAdapter.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  OPTIONS -O2 -pthread
  LIBS pthread
  THREADS)

# A literal of type int given as a width, or a width the type does not allow, must not compile, with the named refusal.
vhal_fail(
  BuilderErrors
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")
