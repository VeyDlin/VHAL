#pragma once
#include "Port/Wrapper.h"
#include "Thread.h"
#include "Timer.h"
#include <cstddef>
#include <cstdint>
#include <chrono>
#include <limits>


namespace OS {
	class Rtos {
	public:
		template<std::size_t stackSize>
		static inline void CreateThread(ThreadStatic<stackSize> &thread, ThreadPriority prior = ThreadPriority::normal, const char *pName = NULL) {
			RtosWrapper::wCreateThreadStatic<Rtos>(thread, pName, prior, thread.stackDepth, thread.stack.data());
		}


		template<std::size_t stackSize>
		static inline void CreateThread(Thread<stackSize> &thread, ThreadPriority prior = ThreadPriority::normal, const char *pName = NULL) {
			RtosWrapper::wCreateThread<Rtos>(thread, pName, prior, thread.stackDepth);
		}


		static inline void Sleep(std::chrono::milliseconds timeOut) {
			RtosWrapper::wSleep(std::chrono::duration_cast<TicksPerSecond>(timeOut).count());
		}


		// The wait of waitTime, rounded up to whole ticks and then one tick longer: the first tick of a wait may be a short one, so the wait
		// is never shorter than waitTime and never shorter than one tick. Event, Mutex and Sleep cut a time to ticks, so the result is given in
		// milliseconds, rounded up, which the cut gives back as the same tick count. A wait too long for the tick counter is waitForEver.
		static inline std::chrono::milliseconds WaitRoundedUp(std::chrono::milliseconds waitTime) {
			using Period = TicksPerSecond::period;
			constexpr std::uint64_t tickNumerator = static_cast<std::uint64_t>(Period::num) * 1000U;
			constexpr std::uint64_t tickDenominator = static_cast<std::uint64_t>(Period::den);

			std::uint64_t milliseconds = static_cast<std::uint64_t>(waitTime.count());
			std::uint64_t ticks = (milliseconds * tickDenominator + tickNumerator - 1U) / tickNumerator + 1U;
			if (ticks >= static_cast<std::uint64_t>(std::numeric_limits<tTime>::max())) {
				return std::chrono::duration_cast<std::chrono::milliseconds>(RtosWrapper::waitForEver);
			}

			std::uint64_t rounded = (ticks * tickNumerator + tickDenominator - 1U) / tickDenominator;
			return std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(rounded));
		}


		static inline void Start() {
			RtosWrapper::wStart();
		}


		static inline bool IsSchedulerRun() {
			return RtosWrapper::wIsSchedulerRun();
		}


		static inline void HandleSysTickInterrupt() {
			RtosWrapper::wHandleSysTickInterrupt();
		}


		friend class RtosWrapper;

	private:
		static inline void Run(void *pContext) {
			static_cast<IThread*>(pContext)->Run();
		}
	};
}
