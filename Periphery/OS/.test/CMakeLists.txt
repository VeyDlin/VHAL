# Host tests of the OS layer on the C++ standard library (VHAL_RTOS_HOST). The threads are real, so the tests are also worth a build with the
# thread sanitizer. config holds the VHALConfig.h of these tests, and support the clock and the timing checks. The tick rate of 100 is a
# program of its own. The death checks are programs that must stop with their message.
set(osHostIncludes
  "${CMAKE_CURRENT_SOURCE_DIR}/config"
  "${CMAKE_CURRENT_SOURCE_DIR}/support"
  "${VHAL_ROOT}/Periphery"
  "${VHAL_ROOT}/Common")

vhal_test(
  TestHostThreads.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

vhal_test(
  TestHostEvents.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

vhal_test(
  TestHostMutex.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

vhal_test(
  TestHostMailBox.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

vhal_test(
  TestHostTimer.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

vhal_test(
  TestHostTimerStates.cpp
  INCLUDES ${osHostIncludes}
  THREADS)

# The tick rate test asks Windows for a 1 ms timer resolution (timeBeginPeriod), which is in winmm.
vhal_test(
  TestHostTickRate.cpp
  INCLUDES ${osHostIncludes}
  DEFINES VHAL_RTOS_HOST_TICK_HZ=100
  LIBS $<$<PLATFORM_ID:Windows>:winmm>
  THREADS)

# The model of the slow wake-up of a waiter (VHAL_RTOS_HOST_MUTEX_WAKE_US, 20 ms): a woken waiter that is still on its way loses the mutex to an
# owner that locks again at once, and gets it only after the wake-up.
vhal_test(
  TestHostMutexWakeUp.cpp
  INCLUDES ${osHostIncludes}
  DEFINES VHAL_RTOS_HOST_MUTEX_WAKE_US=20000
  THREADS)

vhal_check(DeathChecks/RunDeath.cmake ARGS SecondLock INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS ForeignUnlock INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS WaitInInterrupt INCLUDES ${osHostIncludes})
vhal_check(DeathChecks/RunDeath.cmake ARGS RunnerCallInCall INCLUDES ${osHostIncludes})
