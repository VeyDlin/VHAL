#pragma once
#include "Port/Wrapper.h"
#include "EventMode.h"
#include <chrono>
#include <cstddef>


namespace OS {
	class Event {
	public:
		// The bits of an event group that the user may set. A port keeps the others for itself: FreeRTOS keeps control bits in its group
		// (8 usable bits with 16-bit ticks, 24 with 32-bit ticks). A user of the group must not go above this count.
		static constexpr std::size_t BitCount = RtosWrapper::eventBitCount;
		static_assert(BitCount <= sizeof(tEventBits) * 8U, "VHAL: the bits of an event group must fit in tEventBits");
		static constexpr tEventBits defaultMask = { 0b11111111 };

	public:
		inline Event(const std::chrono::milliseconds delay, const tEventBits maskBits) :
			timeOut {
				(std::chrono::duration_cast<TicksPerSecond>(delay)).count()
			}, mask {
				maskBits
			}
		{
			handle = RtosWrapper::wCreateEvent(event);
		}

		inline ~Event() {
			RtosWrapper::wDeleteEvent(handle);
		}

		// Sets the mask bits of the object. A waiter whose condition holds after the bits are set wakes, and the bits it waits for are cleared.
		inline void Signal() {
			RtosWrapper::wSignalEvent(handle, mask);
		}

		// Sets the given bits, in the same way as Signal().
		inline void Signal(tEventBits bits) {
			RtosWrapper::wSignalEvent(handle, bits);
		}

		// Waits with the time-out of the object. The result is the bits of maskBits that are set when the wait ends. With waitAnyBits, a
		// result of 0 is a time-out. With waitAllBits, the wait succeeded when the result equals maskBits, and a smaller result is a
		// time-out. The ports differ in the bits they return on a time-out (FreeRTOS returns every bit of the group, Zephyr returns 0),
		// so the result is masked here.
		inline tEventBits Wait(const EventMode mode = EventMode::waitAnyBits, const tEventBits maskBits = defaultMask) const {
			return RtosWrapper::wWaitEvent(handle, maskBits, timeOut, mode) & maskBits;
		}

		// Waits with a time-out of its own, so two threads can wait on one object with different time-outs. The result has the same
		// meaning as in Wait().
		inline tEventBits WaitFor(const std::chrono::milliseconds waitTime, const tEventBits maskBits = defaultMask, const EventMode mode = EventMode::waitAnyBits) const {
			return RtosWrapper::wWaitEvent(handle, maskBits, std::chrono::duration_cast<TicksPerSecond>(waitTime).count(), mode) & maskBits;
		}

		inline void SetTimeout(std::chrono::milliseconds delay) {
			timeOut = (std::chrono::duration_cast<TicksPerSecond>(delay)).count();
		}

		inline void SetMaskBits(tEventBits maskBits) {
			mask = maskBits;
		}

	private:
		tEventHandle handle { 0 };
		tEvent event;
		tTime timeOut = 1000;
		tEventBits mask { defaultMask };
	};
}
