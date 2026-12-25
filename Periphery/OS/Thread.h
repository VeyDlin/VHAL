#pragma once
#include "Port/Wrapper.h"
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <array>
#include <chrono>
#include <chrono>


namespace OS {
	constexpr tTaskEventMask defaultTaskMaskBits = 0b010101010;


	enum class StackDepth : std::uint16_t {
		minimal = 128U, medium = 256U, big = 512U, biggest = 1024U
	};


	// The depth that gives a stack of the same number of 32-bit words on every port. A depth is in the kernel's own unit: words in FreeRTOS and
	// Zephyr, bytes in the FreeRTOS of ESP-IDF. Code that runs on more than one of them writes ThreadStatic<StackWords(512)>.
	constexpr std::size_t StackWords(std::size_t words) {
		return RtosWrapper::DepthOfWords(words);
	}


	class IThread {
	public:
		friend class Rtos;
		friend class RtosWrapper;


		virtual void Execute() = 0;


		static inline void Sleep(std::chrono::milliseconds timeOut = 1000ms) {
			RtosWrapper::wSleep(std::chrono::duration_cast<TicksPerSecond>(timeOut).count());
		}



		inline void SleepUntil(std::chrono::milliseconds timeOut = 1000ms) {
			RtosWrapper::wSleepUntil(lastWakeTime, std::chrono::duration_cast<TicksPerSecond>(timeOut).count());
		}



		inline void Signal(const tTaskEventMask mask = defaultTaskMaskBits) {
			RtosWrapper::wSignal(handle, mask);
		}



		inline tTaskEventMask WaitForSignal(std::chrono::milliseconds timeOut = 1000ms, const tTaskEventMask mask = defaultTaskMaskBits) {
			return RtosWrapper::wWaitForSignal(mask, std::chrono::duration_cast<TicksPerSecond>(timeOut).count());
		}



		inline void Resume() {
			RtosWrapper::wTaskResume(handle);
		}



		inline void Suspend() {
			RtosWrapper::wTaskSuspend(handle);
		}



		// The bytes of the thread's stack that have never been used, from the kernel's high-water mark. A thread that was not created has
		// no stack to measure: noInit. Where the port does not measure stacks, it gives notSupported.
		inline Result<uint32> GetUnusedStackBytes() const {
			return RtosWrapper::wGetUnusedStackBytes(handle);
		}



	protected:
		tTaskContext context;
		tTaskHandle handle = nullptr;
		tTime lastWakeTime = 0U;

		inline virtual void Run() {
			lastWakeTime = RtosWrapper::wGetTicks();
			Execute();
		}
	};


	template<std::size_t stackSize>
	class ThreadStatic: public IThread {
		friend class Rtos;
		friend class RtosWrapper;

		static constexpr std::size_t stackDepth = stackSize;
		alignas(RtosWrapper::stackAlignment) std::array<tStack, RtosWrapper::StackLength(stackSize)> stack;
	};


	template<std::size_t stackSize>
	class Thread: public IThread {
		friend class Rtos;

		static constexpr std::size_t stackDepth = stackSize;
	};
}
