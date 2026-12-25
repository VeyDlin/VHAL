#pragma once
// A runner that runs the stack in a thread of its own. It meets the contract of StackRunner.h: the ports of several threads call Call and Wait,
// one at a time, and the thread polls the stack.
//
// Who calls what. Call, Wait and WaitForActivity may be called from any thread but the runner's own, and not from the work function, a handler
// of the stack, or a function given to Call or Wait: those run with the lock held, and a second lock of it deadlocks on FreeRTOS and stops on the
// host. SetWork() and Start() are called once, from one thread, before the other threads use the runner. A link's service handler only signals
// the thread, so it may run in an interrupt or inside a call of the stack.
//
// Life. Start() creates the thread, which runs as long as the program does: the OS layer cannot end a thread, so there is no Stop(), and the
// runner must outlive every thread that uses it.
//
// The pass. The thread holds the lock and polls the stack, runs the work function, and polls again while a frame still waits, at most four
// rounds. It reads the next deadline and the bits of the waiters, releases the lock, and signals the waiters.
// If a caller waits for the lock, the thread waits for that caller's turn for pollIntervalMs at most; the caller gives the turn after it has unlocked,
// and a thread that waits for the lock is handed it. A frame that still waits then goes on at once. Otherwise the thread sleeps until a kick, the
// next deadline, or the longest sleep: maximumSleepMs, cut to pollIntervalMs when the link has no service handler. A pass counts for WaitForActivity when a kick or a due deadline caused it, or when it took a frame; the count
// changes at the end of the pass, under the lock.
//
// Signals. The thread's own signal bits carry the kick, the turn and the start. A kick from an interrupt is one task notification sent from the
// interrupt (FreeRTOS: xTaskNotifyFromISR), with no queue behind it: it costs the interrupt a few instructions, and it never waits. Start() creates
// the thread, installs the service handler, and then sends the start bit, so no bit is sent before the thread's handle is set. The thread waits
// with all its bits, so a bit that it does not wait for in that wait is not lost.
//
// Deadlines. A Call, and a Wait whose condition answers true, check the stack's next deadline: when it is before the time at which the thread
// wakes, the thread is signalled. The check runs whatever the time-out of the Wait is, since the condition may have changed the stack.
//
// Waiters. Wait and WaitForActivity claim one bit of the waiters' event under the lock in which their condition was false, and free it under the
// lock. The thread signals every claimed bit after each pass, so a waiter whose condition turns true wakes. Each waiter has its own bit: with one
// shared bit, the first waiter to wake clears it, and a second that has asked but not yet waited sleeps to its time-out. A bit left set by an
// earlier use costs one more question. A waiter that finds no free bit asks again every pollIntervalMs. WaiterCount is the number of bits (1 to 24).
//
// Clocks. Time-outs run on the stack's clock. The OS sleeps in ticks, and the two may drift: a waiter sleeps the rounded ticks of the time left,
// reads the stack's clock after each wake-up, and sleeps again when time is left. Every sleep and wait is rounded with OS::Rtos::WaitRoundedUp,
// so none is cut to nothing. A sleep or a wait is at most LongestSleepMs (30000 ms): that fits a 16-bit tick count at 1000 Hz, so a
// deadline is never hidden by the cap.
//
// WaitForActivity returns the count at once when it differs from the count it was given, so a server loop
// `server.Process(); seen = runner.WaitForActivity(seen, 100U);` misses nothing that happens between the two calls.
#include <Utilities/DataTypes.h>
#include <OS/CriticalSection.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <atomic>
#include <chrono>
#include <cstddef>


// The settings of the thread. pollIntervalMs is the sleep of a waiter that finds no free bit, of a pass without a service handler, and of a wait for
// a caller's turn. maximumSleepMs is the longest sleep of a pass, for what has no deadline of its own, such as the DHCP and DNS timers. Both must
// be above zero, and both are cut to LongestSleepMs.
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
	static constexpr OS::tTaskEventMask KickBit = 1U;
	static constexpr OS::tTaskEventMask TurnBit = 2U;
	static constexpr OS::tTaskEventMask StartBit = 4U;
	static constexpr OS::tTaskEventMask AllBits = KickBit | TurnBit | StartBit;
	static constexpr OS::tEventBits NoBit = 0U;
	static constexpr uint32 LongestSleepMs = 30000U;
	static constexpr uint32 MaximumRounds = 4U;
	static constexpr OS::tEventBits HandoffBit = 1U;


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


	// Holds the lock for one call of the stack. At the end it checks the deadline, then gives up the lock.
	class Hold {
	public:
		explicit Hold(RtosRunner& given) : owner(given) {
			owner.LockForCaller();
		}


		~Hold() {
			owner.CheckDeadline();
			owner.UnlockForCaller();
		}


		Hold(const Hold&) = delete;
		Hold& operator=(const Hold&) = delete;


	private:
		RtosRunner& owner;
	};


	InterfaceType& stack;
	OS::Mutex lock;
	// The waiters' bits. The thread signals the claimed ones after each pass.
	OS::Event waiterEvent{ std::chrono::milliseconds(LongestSleepMs), OS::Event::defaultMask };
	// Signalled by the thread once it holds the lock again, so that a caller that gave it the lock can wait for that.
	OS::Event handoff{ std::chrono::milliseconds(LongestSleepMs), OS::Event::defaultMask };
	Worker worker{ *this };
	Callback::Function<void()> work{};
	RtosRunnerSettings settings{};
	bool started = false;
	bool serviced = false;
	// Guarded by lock.
	OS::tEventBits claimedBits = NoBit;
	uint32 wakeAt = 0U;
	uint32 activityCount = 0U;
	// Guarded by the critical section.
	uint32 callersWaiting = 0U;
	bool turnWanted = false;
	uint32 passesStarted = 0U;
	bool threadWaiting = false;


public:
	explicit RtosRunner(InterfaceType& given) : stack(given) {
	}


	RtosRunner(const RtosRunner&) = delete;
	RtosRunner& operator=(const RtosRunner&) = delete;


	// Sets the function that runs in each pass, with the stack held, after the poll. Call it before Start().
	void SetWork(Callback::Function<void()> function) {
		work = function;
	}


	// Creates the thread, installs the service handler of the link, and lets the thread run. ok; busy when the runner runs already;
	// invalidParameter for a zero pollIntervalMs or maximumSleepMs.
	ResultStatus Start(const RtosRunnerSettings& given = {}) {
		if (started) {
			return ResultStatus::busy;
		}

		if (given.pollIntervalMs == 0U || given.maximumSleepMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		settings = given;
		started = true;
		OS::Rtos::CreateThread(worker, settings.priority, settings.name);
		serviced = stack.SetServiceHandler(EthernetLink::ServiceDelegate::Bind<RtosRunner, &RtosRunner::Kick>(this)) == ResultStatus::ok;
		worker.Signal(StartBit);
		return ResultStatus::ok;
	}


	// Runs function with the stack held, and returns its result. The function must not call the runner.
	template <typename Function>
	auto Call(Function function) {
		Hold hold(*this);
		return function(stack);
	}


	// Asks condition with the stack held until it answers true or timeoutMs has passed on the stack's clock, and returns its last answer. A zero
	// timeout asks once. The wait does not poll the stack: the thread does.
	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		return Await(timeoutMs, [this, &condition]() -> bool {
			return condition(stack);
		});
	}


	// Returns the count of activity, which changes at the end of a pass that a kick or a due deadline caused, or that took a frame. It returns at
	// once when the count differs from seen, and otherwise when it differs, or when timeoutMs has passed.
	uint32 WaitForActivity(uint32 seen, uint32 timeoutMs) {
		static_cast<void>(Await(timeoutMs, [this, seen]() -> bool {
			return activityCount != seen;
		}));

		LockForCaller();
		uint32 count = activityCount;
		UnlockForCaller();
		return count;
	}


private:
	void Kick() {
		worker.Signal(KickBit);
	}


	void LockForCaller() {
		bool threadFirst = false;
		{
			OS::CriticalSection critical;
			callersWaiting++;
			threadFirst = threadWaiting;
		}

		// A thread that waits for the lock has it first: a caller that took the lock at once, every time, would keep it from the thread.
		if (threadFirst) {
			handoff.WaitFor(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(Shorter(settings.pollIntervalMs, LongestSleepMs))), HandoffBit,
				OS::EventMode::waitAnyBits);
		}

		lock.Lock(OS::Mutex::waitForEver);
		{
			OS::CriticalSection critical;
			callersWaiting--;
		}
	}


	// Gives up the lock, then gives the thread its turn when the thread waits for it. Then the caller waits until the thread has started its pass,
	// for pollIntervalMs at most: a caller that locked again at once would keep the lock, since no port hands a mutex over to a waiter.
	void UnlockForCaller() {
		lock.UnLock();
		bool give = false;
		bool threadWanted = false;
		uint32 started = 0U;
		{
			OS::CriticalSection critical;
			give = turnWanted;
			turnWanted = false;
			threadWanted = threadWaiting;
			started = passesStarted;
		}

		if (give) {
			worker.Signal(TurnBit);
		}

		if (!give && !threadWanted) {
			return;
		}

		{
			OS::CriticalSection critical;
			if (passesStarted != started) {
				return;
			}
		}

		handoff.WaitFor(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(Shorter(settings.pollIntervalMs, LongestSleepMs))), HandoffBit,
			OS::EventMode::waitAnyBits);
	}


	// The thread's loop: a pass, then the wait for the next one, for the life of the program.
	void Loop() {
		WaitForStart();
		bool caused = false;
		for (;;) {
			{
				OS::CriticalSection critical;
				threadWaiting = true;
			}

			lock.Lock(OS::Mutex::waitForEver);
			{
				OS::CriticalSection critical;
				threadWaiting = false;
				passesStarted++;
			}

			handoff.Signal(HandoffBit);

			bool tookFrame = stack.HasFrame();
			uint32 rounds = 0U;
			do {
				stack.Poll();
				if (work) {
					work();
				}

				rounds++;
			} while (stack.HasFrame() && rounds < MaximumRounds);

			bool more = stack.HasFrame();
			uint32 passStart = stack.Now();
			uint32 next = stack.MillisecondsToDeadline();
			if (caused || tookFrame) {
				activityCount++;
			}

			bool turn = false;
			{
				OS::CriticalSection critical;
				turn = callersWaiting > 0U;
				turnWanted = turn;
			}

			uint32 sleepMs = (more && !turn) ? 0U : SleepFor(next);
			wakeAt = passStart + sleepMs;
			OS::tEventBits waiters = claimedBits;
			lock.UnLock();

			if (waiters != NoBit) {
				waiterEvent.Signal(waiters);
			}

			bool wakeNow = turn && WaitForTurn(passStart);
			if (more || wakeNow) {
				caused = wakeNow;
			} else {
				caused = WaitForWake(passStart, sleepMs, next);
			}

#ifdef VHAL_RTOS_RUNNER_WINDOW_HOOK
			VHAL_RTOS_RUNNER_WINDOW_HOOK();
#endif
		}
	}


	// Reads the stack's clock with the lock held, outside a pass. The thread counts as a waiter for the lock while it waits for it, as at the start of a
	// pass, so that a caller that unlocks gives it the lock.
	uint32 ReadClockAsThread() {
		{
			OS::CriticalSection critical;
			threadWaiting = true;
		}

		lock.Lock(OS::Mutex::waitForEver);
		uint32 now = stack.Now();
		{
			OS::CriticalSection critical;
			threadWaiting = false;
		}

		handoff.Signal(HandoffBit);
		lock.UnLock();
		return now;
	}


	// Waits for the start bit. The other bits that come before it are sent again, so that none is lost.
	void WaitForStart() {
		for (;;) {
			OS::tTaskEventMask bits = worker.WaitForSignal(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(LongestSleepMs)), AllBits);
			if ((bits & StartBit) != 0U) {
				OS::tTaskEventMask others = bits & ~StartBit;
				if (others != 0U) {
					worker.Signal(others);
				}

				return;
			}
		}
	}


	// Waits for the caller's turn, for pollIntervalMs at most. A kick does not end the wait, since a flood kicks all the time: it is kept, and
	// returned, and the wait goes on with a full poll interval. True when a kick came in the wait.
	bool WaitForTurn(uint32 passStart) {
		uint32 limitMs = Shorter(settings.pollIntervalMs, LongestSleepMs);
		bool kicked = false;
		for (;;) {
			uint32 now = ReadClockAsThread();
			if (Ticks::Elapsed(now, passStart, limitMs)) {
				break;
			}

			OS::tTaskEventMask bits = worker.WaitForSignal(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(limitMs - (now - passStart))), AllBits);
			// The kick is kept before the turn is looked at: one wait can return both, and the kick must not be lost.
			kicked = kicked || (bits & KickBit) != 0U;
			if ((bits & TurnBit) != 0U) {
				break;
			}
		}

		{
			OS::CriticalSection critical;
			turnWanted = false;
		}

		return kicked;
	}


	// The sleep of a pass: the longest that it may sleep, cut to the next deadline and, when no service handler wakes the thread, to the poll
	// interval. A sleep is never zero, so a deadline that is due at once still lets the thread sleep for a tick.
	uint32 SleepFor(uint32 next) const {
		uint32 sleepMs = Shorter(settings.maximumSleepMs, LongestSleepMs);
		if (!serviced) {
			sleepMs = Shorter(sleepMs, settings.pollIntervalMs);
		}

		if (next != Ticks::NoDeadline) {
			sleepMs = Shorter(sleepMs, next);
		}

		return sleepMs == 0U ? 1U : sleepMs;
	}


	// Sleeps until a kick, or until sleepMs has passed on the stack's clock since passStart. True when a kick came, or when the deadline is due.
	bool WaitForWake(uint32 passStart, uint32 sleepMs, uint32 next) {
		uint32 left = sleepMs;
		for (;;) {
			OS::tTaskEventMask bits = worker.WaitForSignal(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(left)), AllBits);
			bool kicked = (bits & KickBit) != 0U;

			uint32 now = ReadClockAsThread();
			bool reached = Ticks::Elapsed(now, passStart, sleepMs);
			bool due = next != Ticks::NoDeadline && Ticks::Elapsed(now, passStart, next);

			if (kicked || reached) {
				return kicked || due;
			}

			left = sleepMs - (now - passStart);
		}
	}


	// Asks predicate with the lock held until it answers true or timeoutMs has passed on the stack's clock, and returns the last answer. The
	// waiter claims its bit in the lock in which the answer was false, and frees it in the lock of the return.
	template <typename Predicate>
	bool Await(uint32 timeoutMs, Predicate predicate) {
		LockForCaller();
		uint32 start = stack.Now();
		UnlockForCaller();

		OS::tEventBits bit = NoBit;
		for (;;) {
			LockForCaller();
			uint32 now = stack.Now();
			bool answer = predicate();
			bool timeUp = timeoutMs == 0U || Ticks::Elapsed(now, start, timeoutMs);
			if (answer) {
				CheckDeadline();
			}

			if (answer || timeUp) {
				claimedBits &= ~bit;
				UnlockForCaller();
				return answer;
			}

			if (bit == NoBit) {
				bit = FreeBit();
				claimedBits |= bit;
			}

			UnlockForCaller();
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


	// Signals the thread when the stack's next deadline is before the time at which it will wake. Called with the lock held.
	void CheckDeadline() {
		if (!started) {
			return;
		}

		uint32 next = stack.MillisecondsToDeadline();
		if (next == Ticks::NoDeadline) {
			return;
		}

		uint32 due = stack.Now() + next;
		if (static_cast<int32>(due - wakeAt) < 0) {
			worker.Signal(KickBit);
		}
	}


	static uint32 Shorter(uint32 first, uint32 second) {
		return first < second ? first : second;
	}
};
