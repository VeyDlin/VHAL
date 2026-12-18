#pragma once
// Desktop stand-in for the VHAL umbrella header, for the adapter base class host tests. The real System declaration is kept,
// so the shared headers compile unchanged. Only the System functions the tests reach are defined here. A critical section is a
// recursive lock, so a test that runs the adapter on two threads gets the exclusion the port's section gives; the shim also keeps
// the depth and counts the enters. A leave on a thread that holds no section has no matching enter on any port, so it aborts.
// The tick is System::tickLow, which GetTick32 reads inline as it does on a port. A test that needs time passing runs a thread
// that advances it once per millisecond, as SysTick would. The RTOS delay handle is defined here because System.cpp is not linked.
#include <System/System.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>


inline volatile uint32 System::tickLow = 0;


// Set by a test around a call that runs as an interrupt would, so System::IsInterrupt() answers as the port does.
inline bool simInterruptContext = false;


inline bool System::IsInterrupt() {
	return simInterruptContext;
}

inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


// The 64-bit clock reads the same fake tick. The millisecond clock of a port is the tick times one, so the shim does the same.
inline uint64 System::GetMs() {
	return tickLow;
}


// Only the RTOS hook yields. Without a hook the wait polls, as the tests of the adapters expect.
inline void System::DelayMs(uint32 delay) {
	if (rtosDelayMsHandle) {
		rtosDelayMsHandle(delay);
	}
}


// The number of critical sections open now. An enter adds one and a leave removes one.
inline int simCriticalDepth = 0;

// Every enter since the start of the test, so a test can count the sections one call takes.
inline uint32 simCriticalEnters = 0;

// Called after each enter, with the depth already counted, and before each leave, with the depth still counted. A test uses it
// to look at the state a section protects while the section is open. Empty by default.
inline std::function<void(bool isEnable)> simCriticalHook;

// The lock behind the sections. It is recursive because the sections nest.
inline std::recursive_mutex simCriticalLock;

// The sections the calling thread holds open.
inline thread_local int simCriticalThreadDepth = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalLock.lock();
		simCriticalThreadDepth++;
		simCriticalDepth++;
		simCriticalEnters++;
		if (simCriticalHook) {
			simCriticalHook(true);
		}
		return;
	}

	if (simCriticalThreadDepth == 0) {
		System::Abort("critical section left without a matching entry", __FILE__, __LINE__);
	}

	if (simCriticalHook) {
		simCriticalHook(false);
	}

	simCriticalDepth--;
	simCriticalThreadDepth--;
	simCriticalLock.unlock();
}


inline void System::Abort(const char* message, const char* file, uint32 line) {
	std::fprintf(stderr, "sim abort: %s (%s:%" PRIu32 ")\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", line);
	std::abort();
}


inline void System::CriticalError(const char* message, const char* file, uint32 line) {
	System::Abort(message, file, line);
}
