#pragma once
// Desktop stand-in for the VHAL umbrella header, for the ENS001 host tests. The real System declaration is kept, so the shared
// headers compile unchanged. Only the System functions the adapters reach are defined here: the tick counter, which advances on
// every read so that the blocking timeouts end, the delay, and the abort paths. Each test includes the register model of the
// part (Ens001Sim.h) before the adapter. The umbrella header of the port (Port/ENS/Adapter.h) is not used here: it includes the
// device header, which needs the CMSIS core headers that the host build does not have.
#include <System/System.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <functional>


// The tick advances on every read, so a poll loop with a timeout ends after the timeout in calls.
inline uint64 simTickCounter = 0;

inline volatile uint32 System::tickLow = 0;

inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


inline uint64 System::GetTick() {
	return ++simTickCounter;
}


inline void System::DelayUs(uint32) { }


// The 64-bit clock is the tick, as on the port, where the millisecond is the tick. Reading it advances it, as GetTick does.
inline uint64 System::GetMs() {
	return GetTick();
}


inline void System::DelayMs(uint32) { }


inline void System::Abort(const char* message, const char* file, uint32 line) {
	std::fprintf(stderr, "sim abort: %s (%s:%" PRIu32 ")\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", line);
	std::abort();
}


inline void System::CriticalError(const char* message, const char* file, uint32 line) {
	System::Abort(message, file, line);
}


// The host runs one thread, so a critical section only counts its entries. A test reads the count to see that an adapter call
// ran in one section.
inline uint32 simCriticalEnters = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalEnters++;
	}
}
