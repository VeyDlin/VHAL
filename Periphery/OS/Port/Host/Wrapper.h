#pragma once
#include "../../EventMode.h"
#include <Utilities/Result/Result.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <thread>

using namespace std::chrono_literals;


// The OS layer on the C++ standard library, for threads on a PC. It lets host tests run threads at the same time, under the thread
// sanitizer. It is not a target port: nothing here stops an interrupt, and a program that uses it has no real interrupts.
//
// What a caller keeps:
// - Threads are detached. A thread object must outlive the thread, and only a thread whose Execute() returns ends before the program. A test program
//   therefore ends with std::_Exit after it has printed its report: a return from main would destroy the thread objects while the threads
//   still use them.
// - Priorities and stack sizes are ignored. A thread that is started runs at once, on the operating system's scheduler.
// - Ticks are milliseconds by default. VHAL_RTOS_HOST_TICK_HZ sets the tick rate. It must divide 1000, so that a tick is a whole number of
//   milliseconds. The clock is std::chrono::steady_clock, and a tick count is 32 bits wide, so it wraps. A time-out is cut to whole ticks
//   as the generic classes cut it, so a wait of 2 ms is no wait at 100 ticks per second.
// - A time-out of Mutex::waitForEver (and of every other waitForEver) is the largest tick count. The constant goes through milliseconds
//   and back, and the way back gives the same count for every tick rate that divides 1000, so Lock(waitForEver) waits for ever and not
//   for a time that was cut. The FreeRTOS port has the same round trip, with portMAX_DELAY, at its tick rate.
// - A mutex is not recursive, as on FreeRTOS. A second lock by its owner with no time-out is a deadlock: the port prints a message and
//   aborts. A lock by the owner with a time-out returns false at the time-out, since nothing can release the mutex while its owner waits.
//   An unlock by a thread that does not own the mutex prints a message and aborts.
// - A wait, a lock, a sleep, a suspend of a thread and an unlock of a mutex abort with a message when they are called in an interrupt.
//   A lock aborts there even with no time-out, where the FreeRTOS port takes the mutex without waiting. The signal, the event signal and
//   the mail box put and get do not wait, so they are allowed in an interrupt, as on the other ports. RunAsInterrupt runs a function as an
//   interrupt does, for the host tests.
// - A mutex is not handed over, as on FreeRTOS: an unlock wakes one waiter, and the waiter takes the mutex only when it runs again, if no
//   other thread took it first (FreeRTOS queue.c, xQueueGenericSend and xQueueSemaphoreTake). VHAL_RTOS_HOST_MUTEX_WAKE_US models the time
//   that a woken waiter takes to run on another core: a waiter that was woken lets that time pass without the port's lock, and then looks at
//   the mutex again, and a thread that locks in that time takes the mutex. A lock that finds the mutex free takes it at once. A time-out
//   still ends the wait at its time. The default, 0, is the plain host wait, which the host's own scheduler decides.
// - Events have the semantics of the FreeRTOS and Zephyr ports. A signal wakes every waiter whose condition holds after the bits are set,
//   and the bits that those waiters wait for are cleared, also when an earlier waiter cleared them. A waiter returns the bits that were
//   set when it woke, and a time-out returns the bits that are set at that moment. The generic Event masks the result.
// - A thread suspends only itself. A resume that comes before the suspend releases it, where FreeRTOS would lose the resume of a task that
//   is not suspended. The host tests can set the FreeRTOS behaviour with SetKeepsEarlyResume(false).
// - A thread's signals are consumed by the wait that returns them. A thread that VHAL did not create gets a signal store of its own.
// - The critical section is one process-wide recursive mutex. It does not use System::CriticalSection, which the host tests of other modules
//   simulate with a counter.
// - A mail box copies its items into the buffer that the caller gives, as the other ports do.
#ifndef VHAL_RTOS_HOST_TICK_HZ
	#define VHAL_RTOS_HOST_TICK_HZ 1000
#endif

// The time, in microseconds, that a thread woken for a mutex takes before it looks at the mutex again. It models the wake-up of a thread on
// another core under FreeRTOS, where an unlock does not hand the mutex over: the waiter takes it when it runs, if nobody took it first. 0 keeps
// the wait as it was, with no cost. Above 0, the time is spun, not slept: a sleep of 50 microseconds lasts about 15 ms on Windows.
#ifndef VHAL_RTOS_HOST_MUTEX_WAKE_US
	#define VHAL_RTOS_HOST_MUTEX_WAKE_US 0
#endif

static_assert(VHAL_RTOS_HOST_TICK_HZ > 0 && 1000 % VHAL_RTOS_HOST_TICK_HZ == 0, "VHAL: VHAL_RTOS_HOST_TICK_HZ must divide 1000, so a tick is a whole number of milliseconds");


namespace OS {
	enum class ThreadPriority : std::uint8_t {
		clear = 0,
		idle = 1,
		low = 2,
		belowNormal = 3,
		normal = 4,
		aboveNormal = 5,
		high = 6,
		realtime = 7
	};


	using tStack = std::uint32_t;
	using tTaskEventMask = std::uint32_t;
	using tTime = std::uint32_t;
	using tEventBits = std::uint32_t;

	using TicksPerSecond = std::chrono::duration<tTime, std::ratio<1, VHAL_RTOS_HOST_TICK_HZ>>;


	// The signals of one thread. Waits for them use the condition of the same object.
	struct HostTaskContext {
		std::mutex mutex;
		std::condition_variable changed;
		tTaskEventMask bits = 0U;
		bool resumed = false;
		// Set once the creator has detached the thread. The thread starts its work after that (see Spawn).
		std::atomic<bool> detached { false };
	};

	using tTaskContext = HostTaskContext;
	using tTaskHandle = HostTaskContext *;


	// One wait of an event. The waiter is on a list that lives on the waiter's stack, so it is unlinked before its wait returns.
	struct HostEventWaiter {
		tEventBits mask = 0U;
		bool waitAll = false;
		bool satisfied = false;
		tEventBits result = 0U;
		HostEventWaiter *pNext = nullptr;
	};


	struct HostEvent {
		std::mutex mutex;
		std::condition_variable changed;
		tEventBits bits = 0U;
		HostEventWaiter *pWaiters = nullptr;
	};

	using tEvent = HostEvent;
	using tEventHandle = HostEvent *;


	// The state is guarded by mutex. The owner is the thread that holds the lock, or the default thread id when nobody holds it. A lock
	// with a time-out waits on released, and the flag is checked again after each wake-up.
	struct HostMutex {
		std::mutex mutex;
		std::condition_variable released;
		bool locked = false;
		std::thread::id owner { };
	};

	using tMutex = HostMutex;
	using tMutexHandle = HostMutex *;


	struct HostMailBox {
		std::mutex mutex;
		std::condition_variable notFull;
		std::condition_variable notEmpty;
		std::uint8_t *pBuffer = nullptr;
		std::size_t itemSize = 0U;
		std::size_t length = 0U;
		std::size_t head = 0U;
		std::size_t count = 0U;
	};

	using tMailBoxContext = HostMailBox;
	using tMailBoxHandle = HostMailBox *;


	struct RtosWrapper {
		static constexpr TicksPerSecond waitForEver = TicksPerSecond(std::numeric_limits<tTime>::max());
		static constexpr TicksPerSecond notWait = TicksPerSecond(0U);
		// The bits of an event group that the user may set: the host's group has all 32 of its bits.
		static constexpr std::size_t eventBitCount = 32U;

		// A static thread's stack is an array of tStack of the depth it is given. The host port does not run on it.
		static constexpr std::size_t stackAlignment = alignof(tStack);

		static constexpr std::size_t StackLength(std::size_t depth) {
			return depth;
		}

		// The depth of a stack of 32-bit words: a depth is in words on this port.
		static constexpr std::size_t DepthOfWords(std::size_t words) {
			return words;
		}


		// The flag of RunAsInterrupt. A thread that is not in a test's interrupt is not in a handler.
		inline static thread_local bool inHandler = false;


		// Whether a resume that comes before a suspend is kept. The host tests set it to false to run the FreeRTOS behaviour, in which
		// such a resume is lost. The default is true.
		inline static std::atomic<bool> keepsEarlyResume { true };


		static inline void SetKeepsEarlyResume(bool keeps) {
			keepsEarlyResume.store(keeps);
		}


		// Runs the function as an interrupt would run it: the calls that abort on a target abort here too. Only the host tests use it.
		template<typename Function>
		static inline void RunAsInterrupt(Function function) {
			bool previous = inHandler;
			inHandler = true;
			function();
			inHandler = previous;
		}


		static inline bool wInHandlerMode() {
			return inHandler;
		}


		template<typename Owner, typename T>
		static inline void wCreateThreadStatic(T &thread, [[maybe_unused]] const char *pName, [[maybe_unused]] ThreadPriority prior, [[maybe_unused]] const std::uint32_t stackDepth, [[maybe_unused]] tStack *pStack) {
			Spawn<Owner>(thread);
		}


		template<typename Owner, typename T>
		static inline void wCreateThread(T &thread, [[maybe_unused]] const char *pName, [[maybe_unused]] ThreadPriority prior, [[maybe_unused]] const std::uint32_t stackDepth) {
			Spawn<Owner>(thread);
		}


		inline static void wStart() {
		}


		inline static bool wIsSchedulerRun() {
			return true;
		}


		// The host clock is the operating system's, so there is no tick interrupt to pass on.
		inline static void wHandleSysTickInterrupt() {
		}


		inline static void wSleep(const tTime timeOut) {
			if (wInHandlerMode()) {
				Fail("VHAL host port: a sleep in an interrupt, which must not wait");
			}

			if (timeOut == 0U) {
				std::this_thread::yield();
				return;
			}

			std::this_thread::sleep_for(TicksPerSecond(timeOut));
		}


		// The next wake time is the last one plus the period. A wake time that has passed returns at once.
		inline static void wSleepUntil(tTime &last, const tTime timeOut) {
			last = last + timeOut;

			if (wInHandlerMode()) {
				Fail("VHAL host port: a sleep in an interrupt, which must not wait");
			}

			tTime remaining = last - wGetTicks();
			if (remaining > halfTicks) {
				return;
			}

			std::this_thread::sleep_for(TicksPerSecond(remaining));
		}


		inline static void wEnterCriticalSection() {
			CriticalMutex().lock();
		}


		inline static void wLeaveCriticalSection() {
			CriticalMutex().unlock();
		}


		inline static void wSignal(tTaskHandle const &taskHandle, const tTaskEventMask mask) {
			if (taskHandle == nullptr) {
				return;
			}

			{
				std::lock_guard<std::mutex> lock(taskHandle->mutex);
				taskHandle->bits |= mask;
			}
			taskHandle->changed.notify_all();
		}


		// Waits until any signal bit of the thread is set, as the other ports do. All bits are consumed, and the mask only selects the
		// bits that are returned.
		inline static tTaskEventMask wWaitForSignal(const tTaskEventMask mask, tTime timeOut) {
			if (wInHandlerMode()) {
				Fail("VHAL host port: a wait for a signal in an interrupt, which must not wait");
			}

			// A thread that VHAL did not start has no handle, so nothing can signal it: it waits on a context of its own until its time-out. That
			// context is on the stack and not thread_local: MinGW runs the destructor of a thread_local object after the thread's storage is freed.
			tTaskContext unsignalled;
			tTaskContext &context = currentTask != nullptr ? *currentTask : unsignalled;
			std::unique_lock<std::mutex> lock(context.mutex);
			WaitUntil(context.changed, lock, timeOut, [&context]() {
				return context.bits != 0U;
			});

			tTaskEventMask received = context.bits;
			context.bits = 0U;
			return received & mask;
		}


		// Suspends the calling thread until a resume. A thread can only suspend itself on this port. A resume that came before the suspend
		// releases it at once, so a thread that has not reached its suspend yet is not left waiting for a resume that was already given.
		inline static bool wTaskSuspend(tTaskHandle const &taskHandle) {
			if (taskHandle == nullptr) {
				return false;
			}

			if (wInHandlerMode()) {
				Fail("VHAL host port: a suspend in an interrupt, which must not wait");
			}

			if (taskHandle != currentTask) {
				Fail("VHAL host port: a thread can suspend only itself");
			}

			std::unique_lock<std::mutex> lock(taskHandle->mutex);
			if (!keepsEarlyResume.load()) {
				taskHandle->resumed = false;
			}

			taskHandle->changed.wait(lock, [taskHandle]() {
				return taskHandle->resumed;
			});
			taskHandle->resumed = false;
			return true;
		}


		inline static void wTaskResume(tTaskHandle const &taskHandle) {
			if (taskHandle == nullptr) {
				return;
			}

			{
				std::lock_guard<std::mutex> lock(taskHandle->mutex);
				taskHandle->resumed = true;
			}
			taskHandle->changed.notify_all();
		}


		// The host threads run on the host's own stacks, which the port does not measure, so the count is not given on any thread.
		inline static Result<uint32> wGetUnusedStackBytes([[maybe_unused]] tTaskHandle const &taskHandle) {
			return ResultStatus::notSupported;
		}


		inline static tEventHandle wCreateEvent(tEvent &event) {
			return &event;
		}


		inline static void wDeleteEvent([[maybe_unused]] tEventHandle &eventHandle) {
		}


		// Sets the bits, then wakes every waiter whose condition holds with them. The bits of the woken waiters are cleared once all the
		// conditions are checked, so a waiter that clears bits does not keep another one from waking.
		inline static void wSignalEvent(tEventHandle const &eventHandle, const tEventBits mask) {
			HostEvent &event = *eventHandle;

			{
				std::lock_guard<std::mutex> lock(event.mutex);
				event.bits |= mask;

				tEventBits cleared = 0U;
				for (HostEventWaiter *pWaiter = event.pWaiters; pWaiter != nullptr; pWaiter = pWaiter->pNext) {
					if (!pWaiter->satisfied && IsSatisfied(event.bits, pWaiter->mask, pWaiter->waitAll)) {
						pWaiter->satisfied = true;
						pWaiter->result = event.bits;
						cleared |= pWaiter->mask;
					}
				}

				event.bits &= ~cleared;
			}
			event.changed.notify_all();
		}


		// Returns the bits that were set when the waiter woke, and clears the bits it waits for. A time-out returns the bits that are set
		// when it ends, and clears nothing.
		inline static tEventBits wWaitEvent(tEventHandle const &eventHandle, const tEventBits mask, tTime timeOut, OS::EventMode mode) {
			if (wInHandlerMode()) {
				Fail("VHAL host port: an event wait in an interrupt, which must not wait");
			}

			HostEvent &event = *eventHandle;
			HostEventWaiter waiter;
			waiter.mask = mask;
			waiter.waitAll = (mode == OS::EventMode::waitAllBits);

			std::unique_lock<std::mutex> lock(event.mutex);
			if (IsSatisfied(event.bits, mask, waiter.waitAll)) {
				tEventBits result = event.bits;
				event.bits &= ~mask;
				return result;
			}

			if (timeOut == 0U) {
				return event.bits;
			}

			waiter.pNext = event.pWaiters;
			event.pWaiters = &waiter;
			WaitUntil(event.changed, lock, timeOut, [&waiter]() {
				return waiter.satisfied;
			});
			Unlink(event, waiter);

			return waiter.satisfied ? waiter.result : event.bits;
		}


		inline static tMutexHandle wCreateMutex(tMutex &mutex) {
			return &mutex;
		}


		inline static void wDeleteMutex([[maybe_unused]] tMutexHandle &handle) {
		}


		// A lock by the owner cannot succeed. Without a time-out it can never end, so the port aborts. With a time-out it ends at the
		// time-out, and returns false, as no other thread can release the mutex before its owner returns.
		inline static bool wLockMutex(tMutexHandle const &handle, tTime timeOut) {
			if (wInHandlerMode()) {
				Fail("VHAL host port: a mutex lock in an interrupt, which must not wait");
			}

			const std::thread::id self = std::this_thread::get_id();
			std::unique_lock<std::mutex> lock(handle->mutex);
			if (handle->locked && handle->owner == self) {
				if (timeOut == waitForEverTicks) {
					Fail("VHAL host port: a second lock of a mutex by its owner, with no time-out: this is a deadlock");
				}

				// No other thread can release the mutex while its owner waits, so the wait ends at its time-out with no lock.
				lock.unlock();
				std::this_thread::sleep_until(Deadline(timeOut));
				return false;
			}

			if (handle->locked) {
				if (timeOut == 0U) {
					return false;
				}

				// The deadline is taken once, so a waiter that waits again after a wake-up keeps the time-out it was given.
				const bool timed = timeOut != waitForEverTicks;
				const std::chrono::steady_clock::time_point end = timed ? Deadline(timeOut) : std::chrono::steady_clock::time_point();
				for (;;) {
					if (!AwaitFree(handle, lock, timed, end)) {
						return false;
					}

#if VHAL_RTOS_HOST_MUTEX_WAKE_US > 0
					// The woken waiter runs on without the port's lock for the model's time, and then it looks at the mutex again.
					lock.unlock();
					const auto wakeEnd = std::chrono::steady_clock::now() + std::chrono::microseconds(VHAL_RTOS_HOST_MUTEX_WAKE_US);
					while (std::chrono::steady_clock::now() < wakeEnd) {
						std::this_thread::yield();
					}

					lock.lock();
					if (!handle->locked) {
						break;
					}
#else
					break;
#endif
				}
			}

			handle->locked = true;
			handle->owner = self;
			return true;
		}


		inline static void wUnLockMutex(tMutexHandle const &handle) {
			if (wInHandlerMode()) {
				Fail("VHAL host port: a mutex unlock in an interrupt");
			}

			{
				std::lock_guard<std::mutex> lock(handle->mutex);
				if (!handle->locked || handle->owner != std::this_thread::get_id()) {
					Fail("VHAL host port: an unlock of a mutex by a thread that does not own it");
				}

				handle->locked = false;
				handle->owner = std::thread::id();
			}
			handle->released.notify_one();
		}


		inline static tTime wGetTicks() {
			using HostTicks = std::chrono::duration<std::uint64_t, std::ratio<1, VHAL_RTOS_HOST_TICK_HZ>>;

			std::chrono::steady_clock::duration now = std::chrono::steady_clock::now().time_since_epoch();
			std::uint64_t ticks = std::chrono::duration_cast<HostTicks>(now).count();
			return static_cast<tTime>(ticks);
		}


		// The item is copied into the buffer. An interrupt does not wait, so a put that finds the mailbox full returns false at once.
		inline static bool wMailBoxPut(tMailBoxHandle &handle, const void *pItem, tTime timeOut) {
			std::unique_lock<std::mutex> lock(handle->mutex);
			tTime effectiveTimeOut = wInHandlerMode() ? 0U : timeOut;
			if (!WaitUntil(handle->notFull, lock, effectiveTimeOut, [handle]() {
				return handle->count < handle->length;
			})) {
				return false;
			}

			std::size_t slot = (handle->head + handle->count) % handle->length;
			std::memcpy(handle->pBuffer + slot * handle->itemSize, pItem, handle->itemSize);
			handle->count++;
			lock.unlock();

			handle->notEmpty.notify_one();
			return true;
		}


		// The queue keeps the buffer of the caller, which must hold length items of itemSize bytes.
		inline static tMailBoxHandle wMailBoxCreate(std::uint16_t length, std::uint16_t itemSize, std::uint8_t *pBuffer, tMailBoxContext &context) {
			context.pBuffer = pBuffer;
			context.itemSize = itemSize;
			context.length = length;
			return &context;
		}


		inline static bool wMailBoxGet(tMailBoxHandle &handle, void *pItem, tTime timeOut) {
			std::unique_lock<std::mutex> lock(handle->mutex);
			tTime effectiveTimeOut = wInHandlerMode() ? 0U : timeOut;
			if (!WaitUntil(handle->notEmpty, lock, effectiveTimeOut, [handle]() {
				return handle->count > 0U;
			})) {
				return false;
			}

			std::memcpy(pItem, handle->pBuffer + handle->head * handle->itemSize, handle->itemSize);
			handle->head = (handle->head + 1U) % handle->length;
			handle->count--;
			lock.unlock();

			handle->notFull.notify_one();
			return true;
		}


		inline static void wMailBoxDelete([[maybe_unused]] tMailBoxHandle &queue) {
		}


	private:
		static constexpr tTime waitForEverTicks = std::numeric_limits<tTime>::max();
		static constexpr tTime halfTicks = std::numeric_limits<tTime>::max() / 2U;


		// The context of the thread that runs now, or null in the main thread and in any other thread that VHAL did not start.
		inline static thread_local tTaskHandle currentTask = nullptr;


		[[noreturn]] static inline void Fail(const char *pMessage) {
			std::fprintf(stderr, "%s\n", pMessage);
			std::fflush(stderr);
			std::abort();
		}


		static inline std::recursive_mutex &CriticalMutex() {
			static std::recursive_mutex mutex;
			return mutex;
		}


		static inline std::chrono::steady_clock::time_point Deadline(const tTime timeOut) {
			return std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(TicksPerSecond(timeOut));
		}


		static inline bool IsSatisfied(const tEventBits bits, const tEventBits mask, const bool waitAll) {
			if (waitAll) {
				return (bits & mask) == mask;
			}

			return (bits & mask) != 0U;
		}


		// Waits until the predicate holds, or until the time-out ends. A forever wait returns only when the predicate holds, and a wait of
		// 0 ticks checks the predicate once. The result is whether the predicate holds at the end.
		template<typename Predicate>
		static inline bool WaitUntil(std::condition_variable &changed, std::unique_lock<std::mutex> &lock, const tTime timeOut, Predicate predicate) {
			if (timeOut == waitForEverTicks) {
				changed.wait(lock, predicate);
				return true;
			}

			if (timeOut == 0U) {
				return predicate();
			}

			return changed.wait_until(lock, Deadline(timeOut), predicate);
		}


		// Waits until the mutex is free, until the deadline when timed. Returns whether the mutex is free at the end.
		static inline bool AwaitFree(HostMutex *handle, std::unique_lock<std::mutex> &lock, const bool timed, const std::chrono::steady_clock::time_point end) {
			const auto isFree = [handle]() {
				return !handle->locked;
			};

			if (!timed) {
				handle->released.wait(lock, isFree);
				return true;
			}

			return handle->released.wait_until(lock, end, isFree);
		}


		static inline void Unlink(HostEvent &event, const HostEventWaiter &waiter) {
			HostEventWaiter **ppLink = &event.pWaiters;
			while (*ppLink != &waiter) {
				ppLink = &(*ppLink)->pNext;
			}

			*ppLink = waiter.pNext;
		}


		// The entry of every VHAL thread on this port. It sets the thread's context as the one its signals use, then runs the owner's Run.
		template<typename Owner, typename T>
		static void Entry(T *pThread) {
			while (!pThread->context.detached.load()) {
				std::this_thread::yield();
			}

			currentTask = &pThread->context;
			Owner::Run(pThread);
		}


		// Marks the thread as created and starts it detached. The thread object is the context of the thread's signals. The thread waits for its
		// detach before it works, so it never ends before it: winpthreads, the thread library of MinGW, gives the record of a thread that ended
		// first to another thread while the ending one still uses it (mingw-w64 issue 328, thread.c), and that other thread then hangs or crashes.
		template<typename Owner, typename T>
		static inline void Spawn(T &thread) {
			thread.handle = &thread.context;
			thread.context.detached.store(false);
			std::thread(Entry<Owner, T>, &thread).detach();
			thread.context.detached.store(true);
		}
	};
}
