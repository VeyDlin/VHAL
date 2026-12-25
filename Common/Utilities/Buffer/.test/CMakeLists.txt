# Host tests of the ring buffer. The shim replaces the umbrella header VHAL.h and comes first, then Periphery, then Common, in the
# order the tests were always built with. TestRingBufferStorage checks a static object of a second translation unit.

vhal_test(
  TestRingBuffer.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingBufferStorage.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  SOURCES
    RingSecondUnit.cpp)

vhal_test(
  TestRingBufferModel.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingBufferReadme.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingBufferSpans.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingModes.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingAccessModel.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingSingleWriterThreads.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  THREADS)

vhal_test(
  TestRingOverwrite.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingOverwriteModel.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingOverwriteThreads.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  THREADS)

vhal_test(
  TestPacketQueue.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestVariableRecordQueue.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestVariableRecordQueueReadme.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingAccessReadme.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingRuns.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestCopyBytes.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingRuntimeCapacity.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_test(
  TestRingWriteAhead.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

# The three tests below built with VHAL_SINGLE_CORE, so the singleWriter rings take their compiler-fence form.
vhal_test(
  TestSingleCoreRingModes.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  DEFINES
    VHAL_SINGLE_CORE)

vhal_test(
  TestSingleCorePacketQueue.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  DEFINES
    VHAL_SINGLE_CORE)

vhal_test(
  TestSingleCoreThreads.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  DEFINES
    VHAL_SINGLE_CORE)

vhal_test(
  TestSingleCoreOverwriteThreads.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common"
  DEFINES
    VHAL_SINGLE_CORE)

# The Windows header defines the GetFreeSpace macro, so the test includes it first; its checks run on Windows only.
vhal_test(
  TestWindowsGetFreeSpace.cpp
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_size(size/Size.cmake)

vhal_fail(
  RefusedMembers
  INCLUDES
    shim
    "${VHAL_ROOT}/Periphery"
    "${VHAL_ROOT}/Common")

vhal_declared(
  Test*.cpp
  TestRingBuffer.cpp
  TestRingBufferStorage.cpp
  TestRingBufferModel.cpp
  TestRingBufferReadme.cpp
  TestRingBufferSpans.cpp
  TestRingModes.cpp
  TestRingAccessModel.cpp
  TestRingSingleWriterThreads.cpp
  TestRingOverwrite.cpp
  TestRingOverwriteModel.cpp
  TestRingOverwriteThreads.cpp
  TestPacketQueue.cpp
  TestVariableRecordQueue.cpp
  TestVariableRecordQueueReadme.cpp
  TestRingAccessReadme.cpp
  TestSingleCoreRingModes.cpp
  TestSingleCorePacketQueue.cpp
  TestSingleCoreThreads.cpp
  TestSingleCoreOverwriteThreads.cpp
  TestWindowsGetFreeSpace.cpp
  TestRingRuns.cpp
  TestCopyBytes.cpp
  TestRingRuntimeCapacity.cpp
  TestRingWriteAhead.cpp)
