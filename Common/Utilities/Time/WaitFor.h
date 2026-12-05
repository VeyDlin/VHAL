#pragma once
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <Utilities/DataTypes.h>


// Polls pred until it returns true or ms milliseconds have passed, and returns true when pred held. Returns false on timeout. The
// clock is the 64-bit millisecond count of System::GetMs(), so the limit holds across any wrap of the 32-bit tick.
//
// pred is called first at once, so a condition that is already true costs one call. When an RTOS delay hook is set, the wait yields
// between two polls through System::DelayMs(1), which calls the hook. Without a hook it polls back to back with no delay, so a wait
// on bare metal does not step in 1 ms units. The result is false only when the last call of pred returned false and the limit has
// passed. With ms of zero, pred is called once.
//
// The wait does not allocate and takes no std::function, so pred is a template argument and a lambda inlines.
//
// Precondition: the millisecond clock must move while the wait runs. System does not expose whether a critical section is open, so
// WaitFor cannot refuse one. Inside a critical section or with the interrupts masked the clock stops, and the wait never times out.
// Never call WaitFor there.
template<typename Pred>
bool WaitFor(Pred&& pred, uint32 ms) {
	uint64 start = System::GetMs();
	while (true) {
		if (pred()) {
			return true;
		}

		if (Ticks::Elapsed(System::GetMs(), start, static_cast<uint64>(ms))) {
			return false;
		}

		if (System::rtosDelayMsHandle) {
			System::DelayMs(1);
		}
	}
}
