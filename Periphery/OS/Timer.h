#pragma once
#include "Thread.h"
#include "Rtos.h"
#include "CriticalSection.h"
#include <Utilities/Callback/Function.h>
#include <chrono>
#include <cstdint>


namespace OS {
	// A timer runs Execute() on a thread of its own, once per interval. Start, Stop and Restart may be called from another thread or from
	// an interrupt. The timer must have been created by Rtos::CreateThread before the first call: a call on a timer that was not created
	// is an error.
	//
	// What each call does, by the state the timer is in when the call arrives:
	//
	//   call        Stoped                      Run          Restart
	//   Start()     Run, and the thread wakes   no-op        no-op
	//   Stop()      no-op                       Stoped       Stoped
	//   Restart()   no-op                       Restart      no-op
	//
	// The thread. In Stoped it waits for the signal that Start sends, and it reads the state again after each wait. A signal stays pending
	// until a wait takes it, so a Start that comes before the wait is not lost. In Restart it sets Run and starts the interval again. In Run
	// it sleeps the interval, and then calls Execute() when the state is still Run.
	//
	// The end of Execute(). A one-shot timer (autoReload false) becomes Stoped at the end, but only when no call has changed the state
	// since Execute() began. So a Stop() or a Restart() during Execute() is not overwritten at the end, and a Start() after a Stop() during
	// Execute() keeps the timer running. A Start() during Execute() on a timer that is running does nothing, and the one-shot timer stops
	// at the end. An auto-reload timer keeps its state at the end of Execute().
	//
	// The state, the wake time and the count of changes are read and written under OS::CriticalSection, for a short time, with no wait and
	// no call of Execute() inside. The critical section is safe on one core, on two cores and in an interrupt.
	template<class baseClass>
	class ITimer: public baseClass {
	public:
		enum class State : uint8 {
			Run, Stoped, Restart
		};

		std::chrono::milliseconds interval = 1s;
		bool autoReload = false;


	private:
		tTime sleepOutTime = 0U;
		State state = State::Stoped;
		std::uint32_t changeCount = 0U;


	public:
		virtual void Execute() = 0;


		virtual void Start() {
			bool started = false;

			{
				CriticalSection section;
				if (state == State::Stoped) {
					UpdateSleepOutTime();
					state = State::Run;
					changeCount++;
					started = true;
				}
			}

			if (started) {
				this->Signal();
			}
		}


		virtual void Stop() {
			CriticalSection section;
			if (state != State::Stoped) {
				state = State::Stoped;
				changeCount++;
			}
		}


		virtual void Restart() {
			CriticalSection section;
			if (state == State::Run) {
				state = State::Restart;
				changeCount++;
			}
		}


	protected:
		inline void Run() override {
			this->lastWakeTime = RtosWrapper::wGetTicks();
			while (true) {
				State current = ReadState();

				if (current == State::Stoped) {
					this->WaitForSignal(RtosWrapper::waitForEver);
				} else if (current == State::Restart) {
					LeaveRestart();
				} else {
					SleepInterval();

					std::uint32_t countBefore = 0U;
					if (IsDue(countBefore)) {
						Execute();
						EndExecute(countBefore);
					}
				}
			}
		}


		inline void UpdateSleepOutTime() {
			sleepOutTime = RtosWrapper::wGetTicks() + std::chrono::duration_cast<TicksPerSecond>(interval).count();
		}


	private:
		inline State ReadState() {
			CriticalSection section;
			return state;
		}


		// True when the timer still runs at the end of its interval. count takes the number of changes at that moment, in the same section, so
		// every change after it is one that came during Execute().
		inline bool IsDue(std::uint32_t &count) {
			CriticalSection section;
			count = changeCount;
			return state == State::Run;
		}


		// Sleeps the interval from the moment it starts. A sleep that ends early, because the clock is cut to ticks, sleeps the rest, as long
		// as the timer still runs.
		inline void SleepInterval() {
			{
				CriticalSection section;
				UpdateSleepOutTime();
			}

			this->Sleep(interval);

			tTime time = RtosWrapper::wGetTicks();
			bool sleepMore = false;
			tTime remaining = 0U;
			{
				CriticalSection section;
				sleepMore = state == State::Run && time < sleepOutTime;
				remaining = sleepOutTime - time;
			}

			if (sleepMore) {
				this->Sleep(std::chrono::duration_cast<std::chrono::milliseconds>(static_cast<TicksPerSecond>(remaining)));
			}
		}


		inline void LeaveRestart() {
			CriticalSection section;
			if (state == State::Restart) {
				state = State::Run;
			}
		}


		inline void EndExecute(const std::uint32_t countBefore) {
			CriticalSection section;
			if (!autoReload && state == State::Run && changeCount == countBefore) {
				state = State::Stoped;
				changeCount++;
			}
		}
	};


	template<class baseClass>
	class ITimerHandle: public baseClass {
	public:
		Callback::Function<void()> onTick;

		virtual void Execute() override {
			if(onTick) {
				onTick();
			}
		}
	};


	template<std::size_t stackSize>
	class TimerStatic: public ITimer<ThreadStatic<stackSize>> { };


	template<std::size_t stackSize>
	class Timer: public ITimer<Thread<stackSize>> { };


	template<std::size_t stackSize>
	class TimerHandleStatic: public ITimerHandle<TimerStatic<stackSize>> { };


	template<std::size_t stackSize>
	class TimerHandle: public ITimerHandle<Timer<stackSize>> { };
}
