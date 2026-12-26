#pragma once
#include "../../EventMode.h"
#include <System/System.h>
#include <Utilities/Result/Result.h>

#include <zephyr/kernel.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>

using namespace std::chrono_literals;


// The OS layer on the Zephyr kernel. It gives the same RtosWrapper surface as the FreeRTOS wrapper, so the generic OS classes build
// unchanged. Each thread's kernel objects live in its ZephyrThreadContext, which is embedded in the thread object, so a thread needs
// no kernel heap except for its stack when DYNAMIC_THREAD is on.
namespace OS {
	// VHAL's levels run upwards, and Zephyr's preemptible priorities run downwards (a lower number runs first). RtosWrapper maps one
	// onto the other in ToPriority.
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
	using tTime = k_ticks_t;

	// One tick is 1 / CONFIG_SYS_CLOCK_TICKS_PER_SEC seconds, so a millisecond converted to ticks is truncated. The 1 kHz floor keeps
	// one millisecond at least one tick.
	using TicksPerSecond = std::chrono::duration<tTime, std::ratio<1, CONFIG_SYS_CLOCK_TICKS_PER_SEC>>;

	using tEvent = struct k_event;
	using tEventHandle = struct k_event *;
	using tEventBits = std::uint32_t;

	using tMutex = struct k_mutex;
	using tMutexHandle = struct k_mutex *;

	using tMailBoxContext = struct k_msgq;
	using tMailBoxHandle = struct k_msgq *;


	// A thread's kernel objects. The thread is the object that k_thread_create starts, and the signals are the event object that
	// WaitForSignal and Signal use. The context is the custom data of the running thread, so a wait can find its signals.
	struct ZephyrThreadContext {
		struct k_thread thread;
		struct k_event signals;
	};

	using tTaskContext = ZephyrThreadContext;
	using tTaskHandle = ZephyrThreadContext *;


	static_assert(CONFIG_SYS_CLOCK_TICKS_PER_SEC >= 1000, "VHAL: the Zephyr OS layer needs at least 1000 ticks per second");
	static_assert(CONFIG_NUM_PREEMPT_PRIORITIES >= 8, "VHAL: the Zephyr OS layer maps its eight thread priorities onto preemptible priorities");


	struct RtosWrapper {
		static constexpr std::chrono::milliseconds waitForEver = std::chrono::milliseconds(std::numeric_limits<std::int32_t>::max());
		static constexpr std::chrono::milliseconds notWait = std::chrono::milliseconds(0);
		// The bits of an event group that the user may set: Zephyr's k_event has 32 bits, and none is kept for the kernel.
		static constexpr std::size_t eventBitCount = 32U;

		// A static thread's stack is an array of tStack that starts on the alignment Zephyr gives its stack objects.
		static constexpr std::size_t stackAlignment = Z_KERNEL_STACK_OBJ_ALIGN;


	private:
		// The longest wait that is not forever: a tick count at or above it is K_FOREVER.
		static constexpr tTime waitForEverTicks = std::chrono::duration_cast<TicksPerSecond>(waitForEver).count();


	public:
		// The bytes Zephyr needs for a stack of depth words, including its guard, rounded to whole tStack elements.
		static constexpr std::size_t StackLength(std::size_t depth) {
			return (K_KERNEL_STACK_LEN(depth * sizeof(tStack)) + sizeof(tStack) - 1U) / sizeof(tStack);
		}

		// The depth of a stack of 32-bit words: a depth is in words on this port.
		static constexpr std::size_t DepthOfWords(std::size_t words) {
			return words;
		}


		static inline bool wInHandlerMode() {
			return System::IsInterrupt();
		}


		template<typename Owner, typename T>
		static inline void wCreateThreadStatic(T &thread, const char *pName, ThreadPriority prior, [[maybe_unused]] const std::uint32_t stackDepth, tStack *pStack) {
			// The usable size is the array less Zephyr's reserved bytes, as K_KERNEL_STACK_SIZEOF gives it (include/zephyr/kernel/thread_stack.h:384).
			Spawn<Owner>(thread, pName, reinterpret_cast<k_thread_stack_t *>(pStack), K_KERNEL_STACK_SIZEOF(thread.stack), prior);
		}


		template<typename Owner, typename T>
		static inline void wCreateThread(T &thread, const char *pName, ThreadPriority prior, const std::uint32_t stackDepth) {
#if defined(CONFIG_DYNAMIC_THREAD)
			std::size_t stackSize = stackDepth * sizeof(tStack);
			k_thread_stack_t *pStack = k_thread_stack_alloc(stackSize, 0);

			if (pStack != nullptr) {
				Spawn<Owner>(thread, pName, pStack, stackSize, prior);
			} else {
				thread.handle = nullptr;
			}
#else
			static_assert(sizeof(T) == 0, "dynamic threads need CONFIG_DYNAMIC_THREAD=y");
#endif
		}


		// The kernel starts its scheduler before main, so there is nothing to start here.
		inline static void wStart() {
		}


		inline static bool wIsSchedulerRun() {
			return true;
		}


		// The kernel owns the system tick, so VHAL's tick handler is not used on this port.
		inline static void wHandleSysTickInterrupt() {
		}


		// A sleep in an interrupt returns at once, because an interrupt cannot block (kernel/sleep.c:54 asserts it). A zero sleep yields,
		// as k_sleep(K_NO_WAIT) does (kernel/sleep.c:58-61).
		inline static void wSleep(const tTime timeOut) {
			if (wInHandlerMode()) {
				return;
			}

			if (timeOut <= 0) {
				k_yield();
				return;
			}

			(void)k_sleep(ToTimeout(timeOut));
		}


		inline static void wEnterCriticalSection() {
			System::CriticalSection(true);
		}


		inline static void wLeaveCriticalSection() {
			System::CriticalSection(false);
		}


		// The bits are posted to the thread's signals. A thread that VHAL did not create has no context, so the call does nothing.
		inline static void wSignal(tTaskHandle const &taskHandle, const tTaskEventMask mask) {
			if (taskHandle != nullptr) {
				k_event_post(&taskHandle->signals, mask);
			}
		}


		// Waits for any bit. The safe waits clear the bits they return even with reset false (kernel/events.c:316-318 and
		// :396-398), so every set bit is consumed, as FreeRTOS's xTaskNotifyWait consumes them on exit. A thread with no context returns 0.
		inline static tTaskEventMask wWaitForSignal(const tTaskEventMask mask, tTime timeOut) {
			ZephyrThreadContext *pContext = static_cast<ZephyrThreadContext *>(k_thread_custom_data_get());

			if (pContext == nullptr) {
				return 0U;
			}

			return k_event_wait_safe(&pContext->signals, 0xFFFFFFFFU, false, ToTimeout(timeOut)) & mask;
		}


		inline static bool wTaskSuspend(tTaskHandle const &taskHandle) {
			if (taskHandle == nullptr) {
				return false;
			}

			k_thread_suspend(&taskHandle->thread);
			return true;
		}


		// k_thread_resume is not restricted to threads, so it is called the same way from an interrupt.
		inline static void wTaskResume(tTaskHandle const &taskHandle) {
			if (taskHandle != nullptr) {
				k_thread_resume(&taskHandle->thread);
			}
		}


		// The unused bytes of the thread's stack, from k_thread_stack_space_get. The count is read from the stack's fill pattern, so the
		// kernel has the call only with CONFIG_INIT_STACKS and CONFIG_THREAD_STACK_INFO. Without either the port gives notSupported.
		inline static Result<uint32> wGetUnusedStackBytes(tTaskHandle const &taskHandle) {
#if defined(CONFIG_THREAD_STACK_INFO) && defined(CONFIG_INIT_STACKS)
			if (taskHandle == nullptr) {
				return ResultStatus::noInit;
			}

			std::size_t unused = 0U;
			if (k_thread_stack_space_get(&taskHandle->thread, &unused) != 0) {
				return ResultStatus::error;
			}

			return static_cast<uint32>(unused);
#else
			static_cast<void>(taskHandle);
			return ResultStatus::notSupported;
#endif
		}


		inline static tEventHandle wCreateEvent(tEvent &event) {
			k_event_init(&event);
			return &event;
		}


		inline static void wDeleteEvent([[maybe_unused]] tEventHandle &eventHandle) {
		}


		inline static void wSignalEvent(tEventHandle const &eventHandle, const tEventBits mask) {
			k_event_post(eventHandle, mask);
		}


		// Both waits clear the bits they return, as FreeRTOS's xEventGroupWaitBits does with clear on exit. On timeout nothing is
		// cleared, so the bits stay for the next wait.
		inline static tEventBits wWaitEvent(tEventHandle const &eventHandle, const tEventBits mask, tTime timeOut, OS::EventMode mode) {
			if (mode == OS::EventMode::waitAllBits) {
				return k_event_wait_all_safe(eventHandle, mask, false, ToTimeout(timeOut));
			}

			return k_event_wait_safe(eventHandle, mask, false, ToTimeout(timeOut));
		}


		inline static tMutexHandle wCreateMutex(tMutex &mutex) {
			(void)k_mutex_init(&mutex);
			return &mutex;
		}


		inline static void wDeleteMutex([[maybe_unused]] tMutexHandle &handle) {
		}


		// Zephyr asserts that mutexes are not used in an interrupt (kernel/mutex.c:209 for lock, :415 for unlock), so a lock from an
		// interrupt returns false here.
		inline static bool wLockMutex(tMutexHandle const &handle, tTime timeOut) {
			if (wInHandlerMode()) {
				return false;
			}

			return k_mutex_lock(handle, ToTimeout(timeOut)) == 0;
		}


		inline static void wUnLockMutex(tMutexHandle const &handle) {
			if (wInHandlerMode()) {
				return;
			}

			(void)k_mutex_unlock(handle);
		}


		// The next wake time is the last one plus the period. Zephyr's absolute timeout returns at once if that time has passed.
		inline static void wSleepUntil(tTime &last, const tTime timeOut) {
			last = last + timeOut;

			if (wInHandlerMode()) {
				return;
			}

			(void)k_sleep(K_TIMEOUT_ABS_TICKS(last));
		}


		inline static tTime wGetTicks() {
			return k_uptime_ticks();
		}


		// The item is copied into the queue, so the caller's item is free after the call. In an interrupt the put does not wait.
		inline static bool wMailBoxPut(tMailBoxHandle &handle, const void *pItem, tTime timeOut) {
			return k_msgq_put(handle, pItem, ToTimeout(timeOut)) == 0;
		}


		// The queue keeps VHAL's buffer, which must hold length items of itemSize bytes.
		inline static tMailBoxHandle wMailBoxCreate(std::uint16_t length, std::uint16_t itemSize, std::uint8_t *pBuffer, tMailBoxContext &context) {
			k_msgq_init(&context, reinterpret_cast<char *>(pBuffer), itemSize, length);
			return &context;
		}


		inline static bool wMailBoxGet(tMailBoxHandle &handle, void *pItem, tTime timeOut) {
			return k_msgq_get(handle, pItem, ToTimeout(timeOut)) == 0;
		}


		inline static void wMailBoxDelete([[maybe_unused]] tMailBoxHandle &queue) {
		}


	private:
		// A wait becomes K_NO_WAIT in an interrupt. A tick count of zero or less is K_NO_WAIT, and a count of waitForEver is K_FOREVER,
		// so a forever wait blocks until it is satisfied.
		static inline k_timeout_t ToTimeout(tTime ticks) {
			if (wInHandlerMode() || ticks <= 0) {
				return K_NO_WAIT;
			}

			if (ticks >= waitForEverTicks) {
				return K_FOREVER;
			}

			return K_TICKS(ticks);
		}


		// VHAL's levels map onto the preemptible priorities, with a higher level as a lower Zephyr number. K_PRIO_PREEMPT is the identity
		// (include/zephyr/kernel.h:90).
		static inline int ToPriority(ThreadPriority prior) {
			return K_PRIO_PREEMPT(CONFIG_NUM_PREEMPT_PRIORITIES - 1 - static_cast<int>(prior));
		}


		// The entry of every VHAL thread. It sets the thread's custom data to its context, so WaitForSignal finds the signals, and then
		// runs the owner's Run.
		// The thread type is a template parameter because IThread is declared after this header (Thread.h includes it).
		template<typename Owner, typename T>
		static void Entry(void *pContext, [[maybe_unused]] void *pSecond, [[maybe_unused]] void *pThird) {
			T *pThread = static_cast<T *>(pContext);
			k_thread_custom_data_set(&pThread->context);
			Owner::Run(pContext);
		}


		// Creates the thread and its signals, names it, and points the thread object at its context. The name is only set when Zephyr
		// has CONFIG_THREAD_NAME, because k_thread_name_set is then not built.
		template<typename Owner, typename T>
		static inline void Spawn(T &thread, const char *pName, k_thread_stack_t *pStack, std::size_t stackSize, ThreadPriority prior) {
			k_event_init(&thread.context.signals);
			k_thread_create(&thread.context.thread, pStack, stackSize, Entry<Owner, T>, &thread, nullptr, nullptr, ToPriority(prior), 0, K_NO_WAIT);

#if defined(CONFIG_THREAD_NAME)
			if (pName != nullptr) {
				(void)k_thread_name_set(&thread.context.thread, pName);
			}
#endif

			thread.handle = &thread.context;
		}
	};
}
