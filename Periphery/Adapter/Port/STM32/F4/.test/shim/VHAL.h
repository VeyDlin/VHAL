#pragma once
// Desktop stand-in for the VHAL umbrella header, for the F4 host tests. The real System declaration is kept, so the shared
// headers compile unchanged. Only the System functions the adapters reach are defined here: the tick, which the register
// models advance on each flag read (SimTick.h), the delay, and the abort paths. Each test includes the register model of its
// peripheral (Stm32F4I2cSim.h, Stm32F4SpiSim.h) before the adapter.
#include <System/System.h>
#include <SimTick.h>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <functional>


inline volatile uint32 System::tickLow = 0;

inline std::function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


inline uint64 System::GetTick() {
	return (static_cast<uint64>(simTickHigh) << 32) | System::tickLow;
}


inline void System::DelayUs(uint32) { }


inline void System::Abort(const char* message, const char* file, uint32 line) {
	std::fprintf(stderr, "sim abort: %s (%s:%" PRIu32 ")\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", line);
	std::abort();
}


inline void System::CriticalError(const char* message, const char* file, uint32 line) {
	System::Abort(message, file, line);
}
