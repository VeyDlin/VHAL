#pragma once
#include <System/System.h>
#include <Utilities/Time/Ticks.h>
#include <Utilities/DataTypes.h>
#include <utility>


namespace WaitForDetail {


// The one poll loop of both waits. pred is called first at once, so a condition that is already true costs one call. The wait ends
// with true when pred held, and with false when the last call of pred returned false and ms milliseconds have passed. With ms of zero,
// pred is called once. The clock is the 64-bit millisecond count of System::GetMs(), so the limit holds across any wrap of the 32-bit
// tick. The wait yields through System::DelayMs(1) between two polls only when yield is true and the RTOS delay hook is set.
template<bool yield, typename Pred>
bool Poll(Pred&& pred, uint32 ms) {
	uint64 start = System::GetMs();
	while (true) {
		if (pred()) {
			return true;
		}

		if (Ticks::Elapsed(System::GetMs(), start, static_cast<uint64>(ms))) {
			return false;
		}

		if constexpr (yield) {
			if (System::rtosDelayMsHandle) {
				System::DelayMs(1);
			}
		}
	}
}


}


// Polls pred until it returns true or ms milliseconds have passed, and returns true when pred held. It never yields: between two polls
// it runs straight on, with no call of System::DelayMs and no call of the RTOS hook. Use it where a condition turns within microseconds,
// as the I2C adapter's Await does, so a transfer never waits in 1 ms steps under an RTOS.
//
// The wait does not allocate and takes no std::function, so pred is a template argument and a lambda inlines.
//
// Precondition: the millisecond clock must move while the wait runs. System does not expose whether a critical section is open, so
// WaitFor cannot refuse one. Inside a critical section or with the interrupts masked the clock stops, and the wait never times out.
// Never call WaitFor there.
template<typename Pred>
bool WaitFor(Pred&& pred, uint32 ms) {
	return WaitForDetail::Poll<false>(std::forward<Pred>(pred), ms);
}


// Polls pred as WaitFor does, but between two polls it yields the processor for one millisecond through System::DelayMs(1), when an
// RTOS delay hook is set (System::rtosDelayMsHandle is not empty). Without a hook it polls back to back, as WaitFor does. Use it for a
// wait that can take milliseconds, such as an AT reply or a VUB request, so other tasks run while it waits.
//
// The same precondition as WaitFor applies: the millisecond clock must move while the wait runs, so never call it inside a critical
// section or with the interrupts masked.
template<typename Pred>
bool WaitForYield(Pred&& pred, uint32 ms) {
	return WaitForDetail::Poll<true>(std::forward<Pred>(pred), ms);
}
