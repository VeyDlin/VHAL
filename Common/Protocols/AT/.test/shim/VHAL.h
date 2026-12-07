#pragma once
// Desktop stand-in for the VHAL umbrella header, for the AT host tests. The real System declaration is kept, so the shared headers
// compile unchanged. The tick is the real System::tickLow, which GetTick32 reads inline. The RTOS delay handle is defined here, since
// System.cpp is not linked. Nothing in the description or the value grammar reads the clock, so the tests do not move the tick.
// A critical section protects nothing on the PC, but the shim keeps the depth and counts the enters, so a test can check the sections
// a call takes.
#include <System/System.h>
#include <cstdio>
#include <cstdlib>
#include <functional>


inline volatile uint32 System::tickLow = 0;

inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


// The 64-bit clock reads the same fake tick, widened to 64 bits. The AT tests never move the tick past 2^32, so no wrap is tested here.
inline uint64 System::GetMs() {
	return tickLow;
}


// Only the RTOS hook yields, as it did for the wait before WaitFor. Without a hook the wait polls.
inline void System::DelayMs(uint32 delay) {
	if (rtosDelayMsHandle) {
		rtosDelayMsHandle(delay);
	}
}


// The number of critical sections open now. An enter adds one and a leave removes one.
inline int simCriticalDepth = 0;

// Every enter since the start of the test.
inline uint32 simCriticalEnters = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalDepth++;
		simCriticalEnters++;
		return;
	}

	if (simCriticalDepth == 0) {
		System::Abort("critical section left without a matching entry", __FILE__, __LINE__);
	}

	simCriticalDepth--;
}


inline void System::Abort(const char* message, const char* file, uint32 line) {
#ifdef VHAL_SIZE_IMAGE
	// A size image links no C library abort or stdio: a misuse traps instead, so the image's symbols are the library's own
	static_cast<void>(message);
	static_cast<void>(file);
	static_cast<void>(line);
	__builtin_trap();
#else
	std::fprintf(stderr, "sim abort: %s (%s:%u)\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", static_cast<unsigned int>(line));
	std::abort();
#endif
}
