#pragma once
// Desktop stand-in for the VHAL umbrella header, for the SoftwareI2C host tests. The real System declaration is kept, so the
// driver compiles unchanged. A virtual clock replaces the timer: DelayUs advances it, and each GetTick call advances it by
// simPollCostUs, so a polling loop ends in simulated time. GetTick32 reads System::tickLow, which only TickHandler writes, so
// it stays at 0 here: these tests never wait in I2CAdapter::Await.
#include <System/System.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <functional>


inline uint64 simNowUs = 0;
inline uint32 simPollCostUs = 0;

inline volatile uint32 System::tickLow = 0;

inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


inline uint64 System::GetTick() {
	simNowUs += simPollCostUs;
	return simNowUs / 1000;
}


inline void System::DelayUs(uint32 delay) {
	simNowUs += delay;
}


// The 64-bit clock is the virtual clock in milliseconds, read without advancing it.
inline uint64 System::GetMs() {
	return simNowUs / 1000;
}


// A delay moves the virtual clock, as a busy wait does on a port.
inline void System::DelayMs(uint32 delay) {
	simNowUs += static_cast<uint64>(delay) * 1000;
}


inline void System::Abort(const char *message, const char *file, uint32 line) {
	std::fprintf(stderr, "sim abort: %s (%s:%" PRIu32 ")\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", line);
	std::abort();
}
