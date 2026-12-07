#pragma once
// Desktop stand-in for the VHAL umbrella header, for the WaitFor host tests. The clock is a 64-bit millisecond counter that each
// case sets and moves by hand. DelayMs counts its calls and passes the delay to the RTOS hook when one is set. Without a hook it
// moves the clock forward by the delay, as a busy wait does on a port. The System functions the wait does not reach are left out.
#include <System/System.h>
#include <cstdint>
#include <functional>


inline volatile uint64 simClockMs = 0;

// The number of DelayMs calls since the start of the case, and the delay of the last one.
inline uint32 simDelayCalls = 0;
inline uint32 simLastDelay = 0;


inline uint64 System::GetMs() {
	return simClockMs;
}


inline void System::DelayMs(uint32 delay) {
	simDelayCalls++;
	simLastDelay = delay;
	if (rtosDelayMsHandle && rtosDelayMsHandle(delay)) {
		return;
	}
	simClockMs = simClockMs + delay;
}


inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;
