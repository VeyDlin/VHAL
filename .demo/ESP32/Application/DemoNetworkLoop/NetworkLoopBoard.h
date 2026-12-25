#pragma once
// What the shared network loop self-test (.demo/Shared/NetworkLoop) takes from the chip. The functions are defined in DemoNetworkLoop.cpp. The
// stacks are given in 32-bit words (OS::StackWords), so one number means the same stack on every port.
#include <OS/Thread.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace NetworkLoopBoard {


// The clock of the stacks, in milliseconds, and the clock of the measurements, in microseconds.
uint32 NowMs();
int64 NowUs();


// A random word for the stacks. It does not repeat its sequence after a reset.
uint32 RandomWord();


// The free heap, in bytes.
uint32 FreeHeapBytes();


// Sets the cores on which the thread with this name may run, bit 0 for core 0. The OS layer has no call that pins a thread, so the chip's
// call is used. The thread must exist: it is pinned after it was created.
void SetCoreAffinity(const char* threadName, uint32 coreMask);


inline constexpr uint32 coreZeroMask = 0x1U;
inline constexpr uint32 coreOneMask = 0x2U;
inline constexpr uint32 allCoresMask = coreZeroMask | coreOneMask;


inline constexpr std::size_t runnerStackWords = 768U;
inline constexpr std::size_t workerStackWords = 1024U;
inline constexpr std::size_t testerStackWords = 1024U;


inline constexpr OS::ThreadPriority runnerPriority = OS::ThreadPriority::aboveNormal;
inline constexpr OS::ThreadPriority workerPriority = OS::ThreadPriority::normal;


}
