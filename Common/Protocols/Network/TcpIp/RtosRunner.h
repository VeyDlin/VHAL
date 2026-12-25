#pragma once
// A runner that runs the stack in a thread of its own. It meets the contract of StackRunner.h: the ports of several threads call Call and Wait,
// and the thread polls the stack.
//
// Who calls what. Call, Wait and WaitForActivity may be called from any thread but the runner's own, and not from the work function, a handler
// of the stack, or a function given to Call or Wait: those run with the lock held, and a second lock of it deadlocks on FreeRTOS and stops on the
// host. SetWork() and Start() are called once, from one thread, before the other threads use the runner. A link's service handler only signals
// the thread, so it may run in an interrupt or inside a call of the stack. Wake() is the same signal for everyone else: it takes no lock, so it may
// be called from any thread, from an interrupt and from inside a call of the stack. Before Start() it does nothing. The clock function is called from
// several threads at a time: by the thread's passes and the callers' Call, with the lock, and by the thread while it waits and the callers of Wait
// and WaitForActivity, without it. It must be safe for that.
//
// Life. Start() creates the thread, which runs as long as the program does: the OS layer cannot end a thread, so there is no Stop(), and the
// runner must outlive every thread that uses it.
//
// The gate. There are two mutexes: the gate and the lock of the stack. A caller that finds the lock free, with nobody queued, takes the lock alone,
// which is one mutex operation. Otherwise it takes the gate, sets queued, waits for the lock with the gate held, clears queued, and gives the gate
// back. The thread takes the lock in the same way at the start of each pass. What the gate gives: while a caller waits for the lock with the gate
// held, queued is set, so every other caller goes to the gate and waits behind it. Only a caller that read queued before it was set may take the
// lock once ahead of that caller. A waiter that still waits for the gate is not yet protected: it gets the gate by the rule below, and a caller
// that finds the gate free may take it before the woken waiter runs.
//
// The rule, from FreeRTOS-Kernel queue.c of ESP-IDF v5.5.2. xQueueGenericSend puts the mutex back and readies the first waiter (lines 964 and
// 991 to 993). The woken waiter takes the mutex only when it runs again, in the loop of xQueueSemaphoreTake (line 1725): it takes it if it is
// still free (lines 1735 to 1742), and otherwise it blocks again (line 1829 on SMP, where queueUSE_LOCKS is 0, and line 1896 on one core). So a
// waiter that was woken loses the mutex to a task that was faster. A switch to the woken waiter is asked for only when its priority is above
// the caller's (lines 993 to 999). The gate is therefore not a strict queue: a task that still waits for the gate can be overtaken a few times.
// TestRtosRunnerGate measures it.
//
// Priorities. The thread's priority is for latency on one core: a woken thread of higher priority runs at once, and does not wait until the
// caller that woke it has unlocked and gone on. The gate does not need it: a thread of equal priority is correct too. On one core, a caller of
// higher priority that never blocks keeps the callers of lower priority from running, and the gate does not help there.
//
// The pass. The thread takes the lock as a caller does, then in up to four rounds it polls the stack and runs the work function, while a frame still
// waits. It counts the pass for WaitForActivity if a kick, a due deadline or a frame caused it, asks the waiters' questions and sets the bits of the
// true ones, reads the next deadline, and releases the lock. A pass with frames still waiting goes on at once. Otherwise the thread sleeps until a
// kick, the next deadline, or the longest sleep: maximumSleepMs, cut to pollIntervalMs when the link has no service handler.
//
// Signals. The thread's own signal bits carry the kick and the start. A kick from an interrupt is one task notification sent from the interrupt
// (FreeRTOS: xTaskNotifyFromISR), with no queue behind it: it costs the interrupt a few instructions, and it never waits. Start() creates the
// thread, installs the service handler, and then sends the start bit, so no bit is sent before the thread's handle is set.
//
// Deadlines. A Call checks the stack's next deadline, and so does every question of a Wait or WaitForActivity, whatever its answer: a question
// may send, as a name resolution does. When the deadline is before the time at which the thread wakes, the thread is signalled. The check runs
// whatever the time-out of the Wait is, since the question may have changed the stack.
//
// Waiters. Wait and WaitForActivity ask their question in the lock. A question that is false is registered under a free bit of the waiters' event,
// and the thread asks it again at the end of each pass, in the lock, with the stack held. When the answer is true the thread sets the bit, and the
// waiter returns true at once, without the lock. So a waiter wakes only when its own question is true: the traffic of other waiters does not wake
// it. The thread sets the bit in the lock, so a waiter that times out in the lock finds the bit set or consumed, and no bit is left set for the next
// owner. A question that the thread asks runs on the thread's stack, with the lock held: it must be short, call no function of the runner, and not
// block. It may change the stack, as a function of Call may. A waiter that finds no free bit asks again every pollIntervalMs. WaiterCount is the
// number of bits, from 1 to OS::Event::BitCount: the bits that the port's event group keeps for the user (8 with FreeRTOS's 16-bit ticks, where
// the others are its own).
//
// Clocks. Time-outs run on the stack's clock. The OS sleeps in ticks, and the two may drift: a waiter sleeps the rounded ticks of the time left,
// reads the stack's clock after each wake-up, and sleeps again when time is left. Every sleep and wait is rounded with OS::Rtos::WaitRoundedUp,
// so none is cut to nothing. A sleep or a wait is at most LongestSleepMs (30000 ms): that fits a 16-bit tick count at 1000 Hz, so a deadline is
// never hidden by the cap.
//
// WaitForActivity returns the count at once when it differs from the count it was given, so a server loop
// `if (!server.Process()) { seen = runner.WaitForActivity(seen, 100U); }` misses nothing that happens between the two calls. It waits only after a
// pass of the server that did nothing: a pass takes a part of what has come, and the rest makes no new activity.
#include <Utilities/DataTypes.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>
#include <OS/Thread.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>


// The settings of the thread. pollIntervalMs is the sleep of a waiter that finds no free bit, and of a pass without a service handler.
// maximumSleepMs is the longest sleep of a pass, for what has no deadline of its own, such as the DHCP and DNS timers. Both must be above zero,
// and both are cut to LongestSleepMs.
struct RtosRunnerSettings {
	uint32 pollIntervalMs = 2U;
	uint32 maximumSleepMs = 100U;
	OS::ThreadPriority priority = OS::ThreadPriority::aboveNormal;
	const char* name = "tcpip";
};


template <typename InterfaceType, std::size_t StackDepth, std::size_t WaiterCount = 8U>
class RtosRunner {
	static_assert(WaiterCount >= 1U && WaiterCount <= OS::Event::BitCount, "TcpIp: RtosRunner needs from 1 to OS::Event::BitCount waiters, the bits of one event group");

public:
	using StackType = InterfaceType;
	static constexpr bool HasOwnThread = true;


private:
	static constexpr OS::tTaskEventMask KickBit = 1U;
	static constexpr OS::tTaskEventMask StartBit = 2U;
	static constexpr OS::tTaskEventMask AllBits = KickBit | StartBit;
	static constexpr OS::tEventBits NoBit = 0U;
	static constexpr uint32 LongestSleepMs = 30000U;
	static constexpr uint32 MaximumRounds = 4U;


	// The thread of the runner. Its Execute runs the loop of the owner.
	class Worker : public OS::ThreadStatic<OS::StackWords(StackDepth)> {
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
			owner.AcquireLock();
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


	// The registration of a waiter, under the bit of its index. A waiter that found its condition false claims a free registration in the lock, and
	// registers its condition there. claimed is set by the claim in the lock, and cleared by the owner, with a plain store, once its wait has
	// returned. condition, ask and done are guarded by the lock. done means that the bit is set, or that the owner has consumed it.
	struct Registration {
		std::atomic<bool> claimed{ false };
		void *condition = nullptr;
		bool (*ask)(void *) = nullptr;
		bool done = false;
	};


	InterfaceType& stack;
	OS::Mutex gate;
	OS::Mutex lock;
	// True while a caller holds the gate and waits for the lock. Written only by the gate's holder, and read by each caller before it tries the lock
	// alone. Only load and store are used, since a Cortex-M0 has no read-modify-write.
	std::atomic<bool> queued{ false };
	// The waiters' bits, one for each registration. The thread sets the bit of a waiter whose question is true.
	OS::Event waiterEvent{ std::chrono::milliseconds(LongestSleepMs), OS::Event::defaultMask };
	Worker worker{ *this };
	Callback::Function<void()> work{};
	RtosRunnerSettings settings{};
	bool started = false;
	bool serviced = false;
	// Guarded by lock, except the claimed flags, which are described at Registration.
	std::array<Registration, WaiterCount> registrations{};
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
		serviced = stack.SetServiceHandler(EthernetLink::ServiceDelegate::Bind<RtosRunner, &RtosRunner::Wake>(this)) == ResultStatus::ok;
		worker.Signal(StartBit);
		return ResultStatus::ok;
	}


	// The unused stack of the runner's thread, from the port's measure of the thread. noInit before Start(); notSupported where the port does
	// not measure stacks.
	Result<uint32> GetUnusedStackBytes() const {
		return worker.GetUnusedStackBytes();
	}


	// Runs function with the stack held, and returns its result. The function must not call the runner.
	template <typename Function>
	auto Call(Function function) {
		Hold hold(*this);
		return function(stack);
	}


	// Asks condition with the stack held until it answers true or timeoutMs has passed on the stack's clock, and returns its last answer. A zero
	// timeout asks once. The condition may change the stack, as a function of Call may. A question that is false is asked by the thread at the end of
	// each pass, with the lock held, so it runs on the thread's stack: it must be short, call no function of the runner, and not block. A question that
	// the thread finds true wakes the waiter at once, and the question is not asked again. The wait does not poll the stack: the thread does.
	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		return Await(timeoutMs, [this, &condition]() -> bool {
			return condition(stack);
		});
	}


	// Returns the count of activity, which changes at the end of a pass that a kick, a due deadline or a frame caused. It returns at once when the
	// count differs from seen, and otherwise when it differs, or when timeoutMs has passed.
	uint32 WaitForActivity(uint32 seen, uint32 timeoutMs) {
		uint32 count = seen;
		static_cast<void>(Await(timeoutMs, [this, seen, &count]() -> bool {
			count = activityCount;
			return activityCount != seen;
		}));
		return count;
	}


	// Makes the thread's pass now, and every waiting call's question is asked again at its end. A port's Close() calls it, so a waiting call ends
	// at once and does not wait for the next pass. The link's service handler is this function too. A pass that Wake() causes counts for
	// WaitForActivity, as a kick does. Before Start() it does nothing.
	void Wake() {
		if (!started) {
			return;
		}

		worker.Signal(KickBit);
	}


private:
	// Takes the lock. A caller takes it at once when nobody is queued and the lock is free. Otherwise it takes the gate, is queued while it waits for
	// the lock, and gives the gate back once the lock is held. See the gate in the header comment.
	void AcquireLock() {
		if (!queued.load() && lock.Lock(OS::Mutex::notWait)) {
			return;
		}

		gate.Lock(OS::Mutex::waitForEver);
		queued.store(true);
		lock.Lock(OS::Mutex::waitForEver);
		queued.store(false);
		gate.UnLock();
	}


	// The thread's loop: a pass, then the wait for the next one, for the life of the program.
	void Loop() {
		WaitForStart();
		bool caused = false;
		for (;;) {
			AcquireLock();
			bool tookFrame = stack.HasFrame();
			uint32 rounds = 0U;
			bool more = false;
			do {
				stack.Poll();
				if (work) {
					work();
				}

				rounds++;
				more = stack.HasFrame();
				tookFrame = tookFrame || more;
			} while (more && rounds < MaximumRounds);

			if (caused || tookFrame) {
				activityCount++;
			}

			// The conditions are asked after the poll, so that the deadline read below includes what they have done.
			AskWaiters();
			uint32 passEnd = stack.Now();
			uint32 next = stack.MillisecondsToDeadline();
			uint32 sleepMs = more ? 0U : SleepFor(next);
			wakeAt = passEnd + sleepMs;
			lock.UnLock();

			caused = more ? false : WaitForWake(passEnd, sleepMs, next);
		}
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


	// Sleeps until a kick, or until sleepMs has passed on the stack's clock since passEnd. The time already passed since passEnd comes off
	// each wait. True when a kick came, or when the deadline is due. The clock is read without the lock.
	bool WaitForWake(uint32 passEnd, uint32 sleepMs, uint32 next) {
		for (;;) {
			uint32 now = stack.Now();
			if (Ticks::Elapsed(now, passEnd, sleepMs)) {
				return next != Ticks::NoDeadline && Ticks::Elapsed(now, passEnd, next);
			}

			uint32 left = sleepMs - (now - passEnd);
			OS::tTaskEventMask bits = worker.WaitForSignal(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(left)), AllBits);
			if ((bits & KickBit) != 0U) {
				return true;
			}
		}
	}


	// Asks predicate until it answers true or timeoutMs has passed on the stack's clock, and returns the last answer. A question that is false is
	// asked by the waiter, in the lock; the waiter then registers it under a free bit, and the thread asks it at the end of each pass. When the thread
	// finds it true, it sets the bit, and the waiter returns true at once, without the lock. A waiter that times out takes the lock: if its bit is
	// set, or was set and consumed, the answer is true; otherwise it asks once more and releases its registration.
	template <typename Predicate>
	bool Await(uint32 timeoutMs, Predicate predicate) {
		uint32 start = stack.Now();
		std::size_t slot = WaiterCount;
		for (;;) {
			AcquireLock();
			uint32 now = stack.Now();
			bool answer = slot != WaiterCount && registrations[slot].done;
			if (!answer) {
				answer = predicate();
			}

			bool timeUp = timeoutMs == 0U || Ticks::Elapsed(now, start, timeoutMs);
			CheckDeadline();
			if (answer || timeUp) {
				Release(slot);
				lock.UnLock();
				return answer;
			}

			if (slot == WaiterCount) {
				slot = ClaimSlot();
				if (slot != WaiterCount) {
					Register(slot, &predicate);
				}
			}

			lock.UnLock();
			if (slot == WaiterCount) {
				OS::Rtos::Sleep(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(Shorter(settings.pollIntervalMs, LongestSleepMs))));
				continue;
			}

			uint32 left = Shorter(timeoutMs - (now - start), LongestSleepMs);
			OS::tEventBits bits = waiterEvent.WaitFor(OS::Rtos::WaitRoundedUp(std::chrono::milliseconds(left)), BitOf(slot), OS::EventMode::waitAnyBits);
			if (bits != NoBit) {
				// The thread set the bit when the question was true, so the answer is true, and the registration is freed without the lock.
				registrations[slot].claimed.store(false);
				return true;
			}
		}
	}


	static OS::tEventBits BitOf(std::size_t index) {
		return static_cast<OS::tEventBits>(1U) << static_cast<uint32>(index);
	}


	// The first registration that no waiter holds, claimed in the lock, or WaiterCount when all are held. Called with the lock held.
	std::size_t ClaimSlot() {
		for (std::size_t index = 0U; index < WaiterCount; index++) {
			if (!registrations[index].claimed.load()) {
				registrations[index].claimed.store(true);
				return index;
			}
		}

		return WaiterCount;
	}


	// Registers the question of a waiter under its slot. Called with the lock held.
	template <typename Predicate>
	void Register(std::size_t slot, Predicate *predicate) {
		Registration& registration = registrations[slot];
		registration.condition = predicate;
		registration.ask = &AskCondition<Predicate>;
		registration.done = false;
	}


	template <typename Predicate>
	static bool AskCondition(void *condition) {
		return (*static_cast<Predicate *>(condition))();
	}


	// Frees the registration of a waiter that returns in the lock. A bit that is set for it is consumed first, so the next owner of the bit does not
	// see it. slot is WaiterCount for a waiter that holds none. Called with the lock held.
	void Release(std::size_t slot) {
		if (slot == WaiterCount) {
			return;
		}

		static_cast<void>(waiterEvent.WaitFor(std::chrono::milliseconds(0), BitOf(slot), OS::EventMode::waitAnyBits));
		Registration& registration = registrations[slot];
		registration.condition = nullptr;
		registration.ask = nullptr;
		registration.done = false;
		registration.claimed.store(false);
	}


	// Asks the registered question of each waiter that has not had a true answer yet, and sets the bit of each one that is true. A question runs on
	// the thread's stack, with the lock held. The bits are set in the lock, so a waiter that times out in the lock finds its bit set or consumed.
	// Called with the lock held, after the poll and the count of activity.
	void AskWaiters() {
		OS::tEventBits ready = NoBit;
		for (std::size_t index = 0U; index < WaiterCount; index++) {
			Registration& registration = registrations[index];
			if (registration.claimed.load() && !registration.done && registration.ask(registration.condition)) {
				registration.done = true;
				ready |= BitOf(index);
			}
		}

		if (ready != NoBit) {
			waiterEvent.Signal(ready);
		}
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
