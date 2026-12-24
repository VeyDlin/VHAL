#pragma once
// A runner that runs the stack in a thread of its own. It meets the contract of StackRunner.h, and it is the runner of the socket ports that
// several threads use: each thread makes its own port, and the port's calls reach the stack through Call and Wait, one at a time.
//
// Who calls what. Call, Wait and WaitForActivity may be called from any thread except the runner's own. They must not be called from the work
// function, from a handler of the stack (UDP, DHCP, ARP), or from a function given to Call or Wait: those run with the lock held, and a call of
// the runner from them locks it a second time. FreeRTOS deadlocks on that, and the host port stops with a message. SetWork() and Start() are
// called once, from one thread, before any other thread uses the runner. While the runner runs, the stack is used only through the runner,
// except in the work function, which runs with the stack held. A link's service handler only signals the thread (see EthernetLink.h).
//
// Life. Start() creates the thread. The thread runs as long as the program does: the OS layer has no way to end a thread, so there is no Stop(),
// and the runner must outlive every thread that uses it. A port must not be destroyed while another thread waits in it.
//
// The pass. The thread holds the lock and polls the stack, runs the work function, and reads the stack's next deadline and whether a frame waits.
// It stores the time at which it will wake, takes the mask of the claimed waiter bits, and releases the lock. Then it signals the waiters and
// sleeps until the first of: a signal, the stack's next deadline, maximumSleepMs, and, when the link gives no service handler, pollIntervalMs.
// A pass that found a frame waiting sleeps pollIntervalMs with the lock released before it polls again. No port promises the lock to a waiter that
// an unlock woke, and an owner that unlocks and locks again at once would keep it. The sleep lets the waiters take the lock while it is free.
//
// Signals. A Call or a satisfied Wait with a timeout signals the thread when the stack's deadline is before the time at which the thread will wake,
// so a retransmission that a call arms is not late. The link's service handler signals it when a frame or the link's own work waits. A signal that
// comes before the thread waits stays pending. Other changes of the stack that a waiter asks about are seen at the thread's next pass.
//
// Waiters. Wait and WaitForActivity claim one bit of the waiters' event under the lock in which their condition was false, and free it under the
// lock when they return. The thread signals every claimed bit after each pass, so a waiter whose condition turns true wakes, and a pass that comes
// before the waiter waits is not missed. Each waiter has a bit of its own. With one shared bit, the first waiter to wake clears it, and a second
// waiter that has asked but has not yet waited would sleep to its time-out. A bit left set by an earlier use costs one more question. A waiter
// that finds no free bit asks again every pollIntervalMs. WaiterCount is the number of bits, from 1 to 24.
//
// Clocks. The time-outs of Wait and WaitForActivity run on the stack's clock. The OS sleeps in ticks, and the two clocks may drift: a waiter
// sleeps the rounded ticks of the time left, reads the stack's clock after each wake-up, and sleeps again when time is left. Every sleep and
// wait is rounded up with OS::Rtos::WaitRoundedUp, so no wait is cut to nothing. A wait is at most LongestSleepMs, so a long time-out never wraps.
//
// Wait does not poll the stack: it asks its condition, and the thread polls. Wait with a zero timeout asks once, under the lock, and it does not
// wait and does not signal. WaitForActivity returns at once when the count it was given differs from the current count, which makes a server
// loop safe: `server.Process(); seen = runner.WaitForActivity(seen, 100U);` misses nothing that happens between the two calls.
#include <Utilities/DataTypes.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <chrono>
#include <cstddef>


// The settings of the thread. pollIntervalMs is the sleep of a pass that found a frame waiting, of a link without a service handler, and of a
// waiter that finds no free bit. maximumSleepMs is the longest sleep of a pass, for what has no deadline of its own, such as the DHCP and DNS
// timers. Both must be above zero, and both are cut to LongestSleepMs.
struct RtosRunnerSettings {
	uint32 pollIntervalMs = 2U;
	uint32 maximumSleepMs = 100U;
	OS::ThreadPriority priority = OS::ThreadPriority::aboveNormal;
	const char* name = "tcpip";
};


template <typename InterfaceType, std::size_t StackDepth, std::size_t WaiterCount = 8U>
class RtosRunner {
	static_assert(WaiterCount >= 1U && WaiterCount <= 24U, "TcpIp: RtosRunner needs from 1 to 24 waiters, the bits of one event group");

public:
	using StackType = InterfaceType;
	static constexpr bool HasOwnThread = true;


private:
	static constexpr OS::tEventBits KickBit = 1U;
	static constexpr OS::tEventBits NoBit = 0U;
	static constexpr uint32 LongestSleepMs = 1000U;


	// The thread of the runner. Its Execute runs the loop of the owner.
	class Worker : public OS::ThreadStatic<StackDepth> {
	public:
		explicit Worker(RtosRunner& given) : owner(given) {
		}


		void Execute() override {
			owner.Loop();
		}


	private:
		RtosRunner& owner;
	};


	// Holds the lock for the scope of one call of the stack. At the end it signals the thread if a deadline is now earlier.
	class Hold {
	public:
		explicit Hold(RtosRunner& given) : owner(given) {
			owner.lock.Lock(OS::Mutex::waitForEver);
		}


		~Hold() {
			owner.CheckDeadline();
			owner.lock.UnLock();
		}


		Hold(const Hold&) = delete;
		Hold& operator=(const Hold&) = delete;


	private:
		RtosRunner& owner;
	};


	InterfaceType& stack;
	OS::Mutex lock;
	// The thread's own wake-up: a Call with an earlier deadline, and the link's service handler.
	OS::Event kicks{ std::chrono::milliseconds(LongestSleepMs), KickBit };
	// The waiters' bits. The thread signals the claimed ones after each pass.
	OS::Event waiterEvent{ std::chrono::milliseconds(LongestSleepMs), OS::Event::defaultMask };
	Worker worker{ *this };
	Callback::Function<void()> work{};
	RtosRunnerSettings settings{};
	bool started = false;
	bool serviced = false;
	// Guarded by lock.
	OS::tEventBits claimedBits = NoBit;
	uint32 wakeAt = 0U;
	uint32 activityCount = 0U;


public:
	explicit RtosRunner(InterfaceType& given) : stack(given) {
	}


	RtosRunner(const RtosRunner&) = delete;
	RtosRunner& operator=(const RtosRunner&) = delete;


	// Sets the function that runs in each pass, with the stack held, after the poll. Call it before Start().
	void SetWork(Callback::Function<void()> function) {
		work = function;
	}


	// Installs the service handler of the link and starts the thread. ok; busy when the runner runs already; invalidParameter for a zero
	// pollIntervalMs or maximumSleepMs.
	ResultStatus Start(const RtosRunnerSettings& given = {}) {
		if (started) {
			return ResultStatus::busy;
		}

		if (given.pollIntervalMs == 0U || given.maximumSleepMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		settings = given;
		serviced = stack.SetServiceHandler(EthernetLink::ServiceDelegate::Bind<RtosRunner, &RtosRunner::Kick>(this)) == ResultStatus::ok;
		started = true;
		OS::Rtos::CreateThread(worker, settings.priority, settings.name);
		return ResultStatus::ok;
	}


	// Runs function with the stack held, and returns its result. The function must not call the runner.
	template <typename Function>
	auto Call(Function function) {
		Hold hold(*this);
		return function(stack);
	}


	// Asks condition with the stack held until it answers true or timeoutMs has passed on the stack's clock, and returns its last answer. A zero
	// timeout asks once. The thread polls the stack while the wait lasts.
	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		return Await(timeoutMs, [this, &condition]() -> bool {
			return condition(stack);
		});
	}


	// Returns the count of activity: the passes that a signal or a due deadline caused. It returns at once when the count differs from seen, and
	// otherwise when it differs, or when timeoutMs has passed.
	uint32 WaitForActivity(uint32 seen, uint32 timeoutMs) {
		static_cast<void>(Await(timeoutMs, [this, seen]() -> bool {
			return activityCount != seen;
		}));

		lock.Lock(OS::Mutex::waitForEver);
		uint32 count = activityCount;
		lock.UnLock();
		return count;
	}


private:
	// The service handler of the link. It only signals the thread, so it may run in an interrupt or inside a call of the stack.
	void Kick() {
		kicks.Signal(KickBit);
	}


	// The thread's loop: a pass, then a sleep, for the life of the program.
	void Loop() {
		for (;;) {
			lock.Lock(OS::Mutex::waitForEver);
			stack.Poll();
			if (work) {
				work();
			}

			bool more = stack.HasFrame();
			uint32 passStart = stack.Now();
			uint32 next = stack.MillisecondsToDeadline();
			uint32 sleepMs = SleepFor(next, more);
			wakeAt = passStart + sleepMs;
			OS::tEventBits waiters = claimedBits;
			lock.UnLock();

			if (waiters != NoBit) {
				waiterEvent.Signal(waiters);
			}

			if (more) {
				OS::Rtos::Sleep(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(Shorter(settings.pollIntervalMs, LongestSleepMs))));
			} else {
				WaitForWake(passStart, sleepMs, next);
			}
		}
	}


	// The sleep of a pass: the longest that the pass may sleep, cut to the next deadline and, when no service handler wakes the thread, to the
	// poll interval. A sleep is never zero, so a deadline that is due at once still lets the thread sleep for a tick.
	uint32 SleepFor(uint32 next, bool more) const {
		if (more) {
			return Shorter(settings.pollIntervalMs, LongestSleepMs);
		}

		uint32 sleepMs = Shorter(settings.maximumSleepMs, LongestSleepMs);
		if (!serviced) {
			sleepMs = Shorter(sleepMs, settings.pollIntervalMs);
		}

		if (next != Ticks::NoDeadline) {
			sleepMs = Shorter(sleepMs, next);
		}

		return sleepMs == 0U ? 1U : sleepMs;
	}


	// Sleeps until a signal, or until sleepMs has passed on the stack's clock since passStart. An activity is counted for a signal and for a
	// deadline that is due.
	void WaitForWake(uint32 passStart, uint32 sleepMs, uint32 next) {
		uint32 left = sleepMs;
		for (;;) {
			OS::tEventBits bits = kicks.WaitFor(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(left)), KickBit, OS::EventMode::waitAnyBits);
			bool kicked = (bits & KickBit) != 0U;

			lock.Lock(OS::Mutex::waitForEver);
			uint32 now = stack.Now();
			if (kicked || Ticks::Elapsed(now, passStart, sleepMs)) {
				if (kicked || (next != Ticks::NoDeadline && Ticks::Elapsed(now, passStart, next))) {
					activityCount++;
				}

				lock.UnLock();
				return;
			}

			lock.UnLock();
			left = sleepMs - (now - passStart);
		}
	}


	// Asks predicate with the lock held until it answers true or timeoutMs has passed on the stack's clock, and returns the last answer. The
	// waiter claims its bit in the lock in which the answer was false, and frees it in the lock of the return.
	template <typename Predicate>
	bool Await(uint32 timeoutMs, Predicate predicate) {
		lock.Lock(OS::Mutex::waitForEver);
		uint32 start = stack.Now();
		lock.UnLock();

		OS::tEventBits bit = NoBit;
		for (;;) {
			lock.Lock(OS::Mutex::waitForEver);
			uint32 now = stack.Now();
			bool answer = predicate();
			bool timeUp = timeoutMs == 0U || Ticks::Elapsed(now, start, timeoutMs);
			if (answer || timeUp) {
				if (answer && timeoutMs > 0U) {
					CheckDeadline();
				}

				claimedBits &= ~bit;
				lock.UnLock();
				return answer;
			}

			if (bit == NoBit) {
				bit = FreeBit();
				claimedBits |= bit;
			}

			lock.UnLock();
			if (bit == NoBit) {
				OS::Rtos::Sleep(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(Shorter(settings.pollIntervalMs, LongestSleepMs))));
				continue;
			}

			uint32 left = Shorter(timeoutMs - (now - start), LongestSleepMs);
			waiterEvent.WaitFor(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(left)), bit, OS::EventMode::waitAnyBits);
		}
	}


	// The first waiter bit that no waiter has claimed, or NoBit when all are claimed. Called with the lock held.
	OS::tEventBits FreeBit() const {
		for (std::size_t index = 0U; index < WaiterCount; index++) {
			OS::tEventBits bit = static_cast<OS::tEventBits>(1U) << static_cast<uint32>(index);
			if ((claimedBits & bit) == NoBit) {
				return bit;
			}
		}

		return NoBit;
	}


	// Signals the thread when the stack's next deadline is before the time at which the thread will wake. Called with the lock held, after a
	// call of the stack.
	void CheckDeadline() {
		uint32 next = stack.MillisecondsToDeadline();
		if (next == Ticks::NoDeadline) {
			return;
		}

		uint32 due = stack.Now() + next;
		if (static_cast<int32>(due - wakeAt) < 0) {
			kicks.Signal(KickBit);
		}
	}


	static uint32 Shorter(uint32 first, uint32 second) {
		return first < second ? first : second;
	}
};
