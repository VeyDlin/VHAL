# Host tests of the OS layer on the C++ standard library (VHAL_RTOS_HOST). The threads are real, so the tests also run with the thread sanitizer
# (test.cmd --sanitize, and .design/scripts/sanitize-thread.sh in the container). config holds the VHALConfig.h of these tests, and support
# the clock and the timing checks. The tick rate of 100 is a program of its own. The death checks are programs that must stop with their
# message.
find_package(Threads REQUIRED)

set(osHostIncludes
  "${CMAKE_CURRENT_SOURCE_DIR}/config"
  "${CMAKE_CURRENT_SOURCE_DIR}/support"
  "${VHAL_ROOT}/Periphery"
  "${VHAL_ROOT}/Common")

vhal_test(
  TestHostThreads.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

vhal_test(
  TestHostEvents.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

vhal_test(
  TestHostMutex.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

vhal_test(
  TestHostMailBox.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

vhal_test(
  TestHostTimer.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

vhal_test(
  TestHostTimerStates.cpp
  INCLUDES ${osHostIncludes}
  LIBS Threads::Threads)

# The tick rate test asks Windows for a 1 ms timer resolution (timeBeginPeriod), which is in winmm.
set(osTickRateLibs Threads::Threads)
if(WIN32)
  list(APPEND osTickRateLibs winmm)
endif()

vhal_test(
  TestHostTickRate.cpp
  INCLUDES ${osHostIncludes}
  DEFINES VHAL_RTOS_HOST_TICK_HZ=100
  LIBS ${osTickRateLibs})

vhal_check(DeathChecks/RunDeath.cmake ARGS SecondLock INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS ForeignUnlock INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS WaitInInterrupt INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS RunnerCallInCall INCLUDES ${osHostIncludes})
