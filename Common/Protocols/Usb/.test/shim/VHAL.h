#pragma once
// Desktop stand-in for the VHAL umbrella header, shared by every host test that runs a register model: the software USB device
// (SimUsbDeviceAdapter), the G4 fsdev model and the F4 OTG FS model. Periphery/VHAL.h needs a port and VHALConfig.h, which a PC
// build does not have. The real System declaration is kept, so the shared headers compile unchanged. The System functions the
// host tests reach are defined here, once, so every label links the same definitions.
//
// The tick is a 64-bit count of milliseconds: tickLow holds its low 32 bits and simTickHigh its high bits. By default the tick is the
// wall clock, which the USB tests need: they sleep past their timeouts. A register model that advances the tick itself sets
// simManualTick, and then the tick is the count the model advances (SimStepTick in the F4 folder), so a wait ends after its timeout
// in polls and a test chooses its start tick.
//
// There are no interrupts on the PC, so a critical section protects nothing by itself, but the shim keeps the depth the target
// keeps: sections nest, and only the outermost leave restores the interrupt state the outermost enter found. A leave at depth 0 has
// no matching enter on any port, so it aborts. A test calls SimAssertNoCriticalSection() where no section may be open, so a section
// that a function left open fails the test.
#include <System/System.h>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <thread>


// The low and high words of the tick. A model advances them together, and GetTick joins them.
inline volatile uint32 System::tickLow = 0;

inline uint32 simTickHigh = 0;

// False: the tick follows the wall clock. True: the tick is the count the register model advances.
inline bool simManualTick = false;


inline uint64 System::GetTick() {
	if (!simManualTick) {
		static const std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();
		std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - startTime;
		uint64 wallTick = static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
		System::tickLow = static_cast<uint32>(wallTick);
		simTickHigh = static_cast<uint32>(wallTick >> 32);
	}

	return (static_cast<uint64>(simTickHigh) << 32) | System::tickLow;
}


// The port computes GetMs() as the tick times msPerTick, which is 1, so it returns the tick itself.
inline uint64 System::GetMs() {
	return GetTick();
}


// A delay sleeps on the wall clock. A manual tick moves by the delay, so a model's wait ends in its own time, as the tick does.
inline void System::DelayMs(uint32 delay) {
	if (!simManualTick) {
		std::this_thread::sleep_for(std::chrono::milliseconds(delay));
		return;
	}

	uint64 next = GetTick() + delay;
	System::tickLow = static_cast<uint32>(next);
	simTickHigh = static_cast<uint32>(next >> 32);
}


// The tick counts whole milliseconds, so a microsecond delay is rounded up to the next millisecond.
inline void System::DelayUs(uint32 delay) {
	DelayMs((delay + 999) / 1000);
}


// The number of critical sections open now. An enter adds one and a leave removes one.
inline int simCriticalDepth = 0;


inline void System::CriticalSection(bool isEnable) {
	if (isEnable) {
		simCriticalDepth++;
		return;
	}

	if (simCriticalDepth == 0) {
		System::Abort("critical section left without a matching entry", __FILE__, __LINE__);
	}

	simCriticalDepth--;
}


// The number of critical sections open now. Zero means none is left open.
inline int SimCriticalDepth() {
	return simCriticalDepth;
}


// Aborts when a critical section is still open. The tests call it where the depth must be zero.
inline void SimAssertNoCriticalSection() {
	if (simCriticalDepth != 0) {
		System::Abort("critical section still open", __FILE__, __LINE__);
	}
}


// Set by a test around a call that runs as an interrupt would, so System::IsInterrupt() answers as the port does.
inline bool simInterruptContext = false;


inline bool System::IsInterrupt() {
	return simInterruptContext;
}


// The RTOS delay hook. DelayMs above does not call it, so a wait in these tests polls, as it does with no hook.
inline Callback::Function<bool(uint32 delay)> System::rtosDelayMsHandle = nullptr;


inline void System::Abort(const char* message, const char* file, uint32 line) {
	std::fprintf(stderr, "sim abort: %s (%s:%" PRIu32 ")\n", message != nullptr ? message : "no message", file != nullptr ? file : "?", line);
	std::abort();
}


inline void System::CriticalError(const char* message, const char* file, uint32 line) {
	System::Abort(message, file, line);
}


// The core clock the simulated port reports, in hertz. The F4 adapters budget their polled waits from it (timeout times the clock in kHz).
inline uint32 System::GetCoreClock() {
	return 96'000'000;
}
