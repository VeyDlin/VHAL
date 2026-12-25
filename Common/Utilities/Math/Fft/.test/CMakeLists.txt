# Host tests of the FFT: the tests and the demo, built with the threads library, and the builder error snippets, which must fail with
# their messages.

vhal_test(
  GLOB Test*.cpp EXCEPT TestSourceThreads.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -pthread
  LIBS
    -pthread)

# The source test starts two writer threads.
vhal_test(
  TestSourceThreads.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -pthread
  LIBS
    -pthread
  THREADS)

vhal_test(
  GLOB Demo*.cpp
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery"
  OPTIONS
    -pthread
  LIBS
    -pthread)

vhal_fail(
  BuilderErrors
  INCLUDES
    "${VHAL_ROOT}/.test/shim"
    "${VHAL_ROOT}/Common"
    "${VHAL_ROOT}/Periphery")
