#include <VHAL.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>

#include <chrono>


// The expiry functions run in interrupt context. Each one records what it saw and gives a semaphore or changes a value the thread
// reads, so the test thread never sleeps in an interrupt.
K_SEM_DEFINE(mailboxPutDone, 0, 1);
K_SEM_DEFINE(mutexLockDone, 0, 1);


namespace {


// Each thread object runs its Execute once, so a test that needs a thread owns a file-scope object of its own.
class FlagThread: public OS::ThreadStatic<512> {
public:
	volatile bool ran = false;

	void Execute() override {
		ran = true;
	}
};


class MinimalThread: public OS::ThreadStatic<static_cast<std::size_t>(OS::StackDepth::minimal)> {
public:
	volatile bool ran = false;

	void Execute() override {
		ran = true;
	}
};


volatile std::uint32_t firstRunner = 0U;


class OrderThread: public OS::ThreadStatic<512> {
public:
	std::uint32_t identity = 0U;

	void Execute() override {
		if (firstRunner == 0U) {
			firstRunner = identity;
		}
	}
};


class PeriodThread: public OS::ThreadStatic<512> {
public:
	volatile int64 elapsed = 0;
	volatile bool finished = false;

	void Execute() override {
		int64 start = k_uptime_get();
		for (uint32 index = 0U; index < 5U; index = index + 1U) {
			SleepUntil(10ms);
		}
		elapsed = k_uptime_get() - start;
		finished = true;
	}
};


// Waits for signals twice. The first wait uses the thread's own mask and timeout. The second wait is 20 ms and any mask: after the
// first wait returns, the bits it received are gone, so the second one must time out with 0.
class WaitThread: public OS::ThreadStatic<512> {
public:
	std::chrono::milliseconds timeOut = 100ms;
	OS::tTaskEventMask mask = 0xFFU;
	volatile OS::tTaskEventMask received = 0U;
	volatile OS::tTaskEventMask secondReceived = 0xFFU;
	volatile int64 waitedMs = 0;
	volatile bool finished = false;

	void Execute() override {
		int64 start = k_uptime_get();
		received = WaitForSignal(timeOut, mask);
		waitedMs = k_uptime_get() - start;
		secondReceived = WaitForSignal(20ms, 0xFFU);
		finished = true;
	}
};


class HoldThread: public OS::ThreadStatic<512> {
public:
	OS::Mutex* target = nullptr;
	std::chrono::milliseconds holdTime = 0ms;
	volatile bool held = false;
	volatile int64 releasedAt = 0;
	volatile bool finished = false;

	void Execute() override {
		target->Lock(OS::Mutex::waitForEver);
		held = true;
		OS::Rtos::Sleep(holdTime);
		releasedAt = k_uptime_get();
		target->UnLock();
		finished = true;
	}
};


class IdleThread: public OS::ThreadStatic<512> {
public:
	void Execute() override {
	}
};


// Uses 1 KB of its 2 KB stack, as a local array that is written, so the use is in the stack and not in a register.
class StackUserThread: public OS::ThreadStatic<512> {
public:
	volatile bool finished = false;

	void Execute() override {
		volatile uint8 buffer[1024];
		for (uint32 index = 0U; index < 1024U; index = index + 1U) {
			buffer[index] = static_cast<uint8>(index);
		}
		finished = true;
	}
};


// Waits on a shared event with its own bits and time-out. The test reads the result and the time of the wait after the thread ends.
class EventWaiterThread: public OS::ThreadStatic<512> {
public:
	OS::Event* target = nullptr;
	OS::tEventBits waitBits = 0U;
	std::chrono::milliseconds waitTime = 0ms;
	volatile OS::tEventBits result = 0U;
	volatile int64 waitedMs = 0;
	volatile bool finished = false;

	void Execute() override {
		int64 start = k_uptime_get();
		result = target->WaitFor(waitTime, waitBits);
		waitedMs = k_uptime_get() - start;
		finished = true;
	}
};


OS::MailBox<int, 2> isrBox;
int isrPutValue = 0;
volatile bool isrPutResult = false;

OS::Mutex isrMutex;
volatile bool isrLockResult = true;

WaitThread isrThread;

EventWaiterThread eventWaiterOne;
EventWaiterThread eventWaiterTwo;
EventWaiterThread eventWaiterThree;
EventWaiterThread eventWaiterFour;

OS::TimerHandleStatic<512> ticker;
volatile uint32 tickCount = 0U;

volatile uint32 counterExpiries = 0U;


// A Put with a 100 ms timeout from an expiry. It must return at once, because an interrupt cannot wait.
void MailboxPutExpiry([[maybe_unused]] struct k_timer* timer) {
	isrPutValue = 42;
	isrPutResult = isrBox.Put(isrPutValue, 100ms);
	k_sem_give(&mailboxPutDone);
}


// A Lock from an expiry. Zephyr forbids mutex operations in an interrupt, so the OS layer returns false.
void MutexLockExpiry([[maybe_unused]] struct k_timer* timer) {
	isrLockResult = isrMutex.Lock();
	k_sem_give(&mutexLockDone);
}


void SignalExpiry([[maybe_unused]] struct k_timer* timer) {
	isrThread.Signal(0b100U);
}


void CounterExpiry([[maybe_unused]] struct k_timer* timer) {
	counterExpiries = counterExpiries + 1U;
}


K_TIMER_DEFINE(mailboxPutTimer, MailboxPutExpiry, nullptr);
K_TIMER_DEFINE(mutexLockTimer, MutexLockExpiry, nullptr);
K_TIMER_DEFINE(signalTimer, SignalExpiry, nullptr);
K_TIMER_DEFINE(counterTimer, CounterExpiry, nullptr);


FlagThread flagThread;
MinimalThread minimalThread;
StackUserThread stackUserThread;
IdleThread stackIdleThread;
IdleThread notCreatedThread;
IdleThread boundsThread;
OrderThread highOrder;
OrderThread lowOrder;
PeriodThread periodThread;
WaitThread signalThread;
WaitThread timeoutThread;
IdleThread foreignThread;
HoldThread notWaitHolder;
HoldThread foreverHolder;
OS::Mutex notWaitMutex;
OS::Mutex foreverMutex;


}


// The suite's setup, run once before the first test. A VHAL application calls System::Init from Bsp::Init, and the OS tests need the
// same start-up.
void* SuiteSetup() {
	System::Init();
	return nullptr;
}


ZTEST_SUITE(vhal_os, nullptr, SuiteSetup, nullptr, nullptr, nullptr);


ZTEST(vhal_os, test_static_thread_runs) {
	flagThread.ran = false;
	OS::Rtos::CreateThread(flagThread, OS::ThreadPriority::normal, "flag");
	k_msleep(10);

	zassert_true(flagThread.ran, "a static thread did not run within 10 ms");
}


ZTEST(vhal_os, test_static_thread_minimal_stack) {
	minimalThread.ran = false;
	OS::Rtos::CreateThread(minimalThread, OS::ThreadPriority::normal, "minimal");
	k_msleep(10);

	zassert_true(minimalThread.ran, "the thread with the minimal stack did not run to its end");
}


// A thread that was not created has no count: noInit. Every created thread's count is at most its stack, on every platform.
ZTEST(vhal_os, test_unused_stack_bounds) {
	OS::Rtos::CreateThread(boundsThread, OS::ThreadPriority::normal, "bounds");
	k_msleep(10);

	Result<uint32> bounded = boundsThread.GetUnusedStackBytes();
	zassert_true(bounded.IsOk(), "GetUnusedStackBytes failed for a created thread");
	zassert_true(bounded.Value() <= 2048U, "the thread has %u unused bytes of a 2048-byte stack", bounded.Value());

	Result<uint32> none = notCreatedThread.GetUnusedStackBytes();
	zassert_true(none.IsErr() && none.Error() == ResultStatus::noInit, "a thread that was not created did not give noInit");
}


// The thread that used 1 KB of its stack has at least 900 bytes less unused than the idle one. native_sim runs each thread on a host
// pthread stack, not on the Zephyr stack that this count reads, so the test runs on the other platforms only (the board of testcase.yaml).
#ifndef CONFIG_ARCH_POSIX
ZTEST(vhal_os, test_unused_stack_counts_use) {
	stackUserThread.finished = false;
	OS::Rtos::CreateThread(stackUserThread, OS::ThreadPriority::normal, "stack-user");
	OS::Rtos::CreateThread(stackIdleThread, OS::ThreadPriority::normal, "stack-idle");
	k_msleep(10);

	zassert_true(stackUserThread.finished, "the thread that uses its stack did not finish");

	Result<uint32> user = stackUserThread.GetUnusedStackBytes();
	Result<uint32> idle = stackIdleThread.GetUnusedStackBytes();
	zassert_true(user.IsOk() && idle.IsOk(), "GetUnusedStackBytes failed for a created thread");
	zassert_true(idle.Value() >= user.Value() + 900U, "unused stack: idle %u, user %u", idle.Value(), user.Value());
}
#endif


ZTEST(vhal_os, test_priority_order) {
	firstRunner = 0U;
	highOrder.identity = 1U;
	lowOrder.identity = 2U;

	// The threads are created while the scheduler is locked, so both are ready when it unlocks. The high one must run first.
	k_sched_lock();
	OS::Rtos::CreateThread(lowOrder, OS::ThreadPriority::low, "low");
	OS::Rtos::CreateThread(highOrder, OS::ThreadPriority::high, "high");
	k_sched_unlock();
	k_msleep(10);

	zassert_equal(firstRunner, 1U, "the low-priority thread ran before the high-priority one");
}


ZTEST(vhal_os, test_sleep_duration) {
	int64 start = k_uptime_get();
	OS::Rtos::Sleep(20ms);
	int64 elapsed = k_uptime_get() - start;

	zassert_between_inclusive(elapsed, 20LL, 22LL, "Sleep(20 ms) took %lld ms", elapsed);
}


ZTEST(vhal_os, test_sleep_one_ms) {
	int64 start = k_uptime_get();
	OS::Rtos::Sleep(1ms);
	int64 elapsed = k_uptime_get() - start;

	zassert_true(elapsed >= 1LL, "Sleep(1 ms) took %lld ms", elapsed);
}


ZTEST(vhal_os, test_sleep_until_period) {
	periodThread.finished = false;
	OS::Rtos::CreateThread(periodThread, OS::ThreadPriority::normal, "period");
	k_msleep(80);

	zassert_true(periodThread.finished, "the periodic thread did not finish in 80 ms");
	zassert_between_inclusive(periodThread.elapsed, 50LL, 52LL, "five SleepUntil(10 ms) took %lld ms", periodThread.elapsed);
}


ZTEST(vhal_os, test_signal_and_wait) {
	signalThread.mask = 0b10U;
	signalThread.timeOut = 100ms;
	signalThread.finished = false;
	OS::Rtos::CreateThread(signalThread, OS::ThreadPriority::normal, "signal");
	k_msleep(10);

	signalThread.Signal(0b11U);
	k_msleep(40);

	zassert_true(signalThread.finished, "the waiting thread did not finish");
	zassert_equal(signalThread.received, 0b10U, "WaitForSignal returned %u", signalThread.received);
	zassert_equal(signalThread.secondReceived, 0U, "the bits were not consumed by the first wait");
}


ZTEST(vhal_os, test_wait_for_signal_timeout) {
	timeoutThread.mask = 0xFFU;
	timeoutThread.timeOut = 20ms;
	timeoutThread.finished = false;
	OS::Rtos::CreateThread(timeoutThread, OS::ThreadPriority::normal, "timeout");
	k_msleep(60);

	zassert_true(timeoutThread.finished, "the waiting thread did not finish");
	zassert_equal(timeoutThread.received, 0U, "WaitForSignal returned bits with no signal");
	zassert_true(timeoutThread.waitedMs >= 20LL, "WaitForSignal(20 ms) returned after %lld ms", timeoutThread.waitedMs);
}


ZTEST(vhal_os, test_wait_for_signal_foreign_thread) {
	// The test runs on a thread that VHAL did not create. Its custom data is empty, so the wait returns 0 and does not touch the kernel.
	OS::tTaskEventMask result = foreignThread.WaitForSignal(100ms, 0xFFU);

	zassert_equal(result, 0U, "WaitForSignal on a foreign thread returned %u", result);
}


ZTEST(vhal_os, test_event_any_and_all) {
	OS::Event event(100ms, 0b01U);

	event.Signal();
	OS::tEventBits anyBits = event.Wait(OS::EventMode::waitAnyBits, 0b11U);
	zassert_equal(anyBits, 0b01U, "Wait(any) returned %u after one bit was set", anyBits);

	// Only one of the two bits is set, so Wait(all) times out with 0, and the bit that is set stays for the next wait.
	event.SetTimeout(20ms);
	event.Signal();
	OS::tEventBits allBits = event.Wait(OS::EventMode::waitAllBits, 0b11U);
	zassert_equal(allBits, 0U, "Wait(all) returned %u with one of two bits set", allBits);

	OS::tEventBits laterBits = event.Wait(OS::EventMode::waitAnyBits, 0b01U);
	zassert_equal(laterBits, 0b01U, "a later Wait(any) returned %u, the timed-out bit was lost", laterBits);
}


// Two threads wait on one event with their own bits and time-outs. The signal is for the second one's bit, so it wakes at once, and the
// first one ends by its own time-out with no bits.
ZTEST(vhal_os, test_event_waiters_own_bits_and_time_outs) {
	OS::Event shared(100ms, 0b11U);
	eventWaiterOne.target = &shared;
	eventWaiterOne.waitBits = 0b01U;
	eventWaiterOne.waitTime = 20ms;
	eventWaiterOne.finished = false;
	eventWaiterTwo.target = &shared;
	eventWaiterTwo.waitBits = 0b10U;
	eventWaiterTwo.waitTime = 200ms;
	eventWaiterTwo.finished = false;
	OS::Rtos::CreateThread(eventWaiterOne, OS::ThreadPriority::normal, "one");
	OS::Rtos::CreateThread(eventWaiterTwo, OS::ThreadPriority::normal, "two");
	k_msleep(5);

	shared.Signal(0b10U);
	k_msleep(60);

	zassert_true(eventWaiterTwo.finished, "the waiter for bit 1 did not finish");
	zassert_equal(eventWaiterTwo.result, 0b10U, "the waiter for bit 1 returned %u", eventWaiterTwo.result);
	zassert_true(eventWaiterTwo.waitedMs < 50LL, "the waiter for bit 1 ended after %lld ms, not by its signal", eventWaiterTwo.waitedMs);
	zassert_true(eventWaiterOne.finished, "the waiter for bit 0 did not finish");
	zassert_equal(eventWaiterOne.result, 0U, "the waiter for bit 0 returned %u with no bit set", eventWaiterOne.result);
	zassert_true(eventWaiterOne.waitedMs >= 20LL, "WaitFor(20 ms) returned after %lld ms", eventWaiterOne.waitedMs);
}


ZTEST(vhal_os, test_event_bits_set_before_wait) {
	OS::Event event(100ms, 0b11U);
	event.Signal(0b101U);

	int64 start = k_uptime_get();
	OS::tEventBits first = event.WaitFor(10ms, 0b100U);
	int64 elapsed = k_uptime_get() - start;
	zassert_equal(first, 0b100U, "WaitFor on a bit set before the wait returned %u", first);
	zassert_true(elapsed < 5LL, "WaitFor on a bit set before the wait took %lld ms", elapsed);

	// The bit was consumed, so the second wait ends by its time-out. The bit 0 was not in its mask, so it stays set.
	start = k_uptime_get();
	OS::tEventBits second = event.WaitFor(10ms, 0b100U);
	elapsed = k_uptime_get() - start;
	zassert_equal(second, 0U, "the consumed bit was still returned: %u", second);
	zassert_true(elapsed >= 10LL, "the second WaitFor returned after %lld ms, before its time-out", elapsed);

	OS::tEventBits kept = event.WaitFor(10ms, 0b001U);
	zassert_equal(kept, 0b001U, "bit 0 was lost after a wait for bit 2: %u", kept);
}


// Two threads wait for the same bit in the any mode. One signal for that bit wakes both, and each returns the bit.
ZTEST(vhal_os, test_event_one_signal_wakes_both_waiters) {
	OS::Event shared(100ms, 0b11U);
	eventWaiterThree.target = &shared;
	eventWaiterThree.waitBits = 0b01U;
	eventWaiterThree.waitTime = 200ms;
	eventWaiterThree.finished = false;
	eventWaiterFour.target = &shared;
	eventWaiterFour.waitBits = 0b11U;
	eventWaiterFour.waitTime = 200ms;
	eventWaiterFour.finished = false;
	OS::Rtos::CreateThread(eventWaiterThree, OS::ThreadPriority::normal, "three");
	OS::Rtos::CreateThread(eventWaiterFour, OS::ThreadPriority::normal, "four");
	k_msleep(5);

	shared.Signal(0b01U);
	k_msleep(20);

	zassert_true(eventWaiterThree.finished && eventWaiterFour.finished, "a waiter did not wake from the signal");
	zassert_equal(eventWaiterThree.result, 0b01U, "the waiter for bit 0 returned %u", eventWaiterThree.result);
	zassert_equal(eventWaiterFour.result, 0b01U, "the waiter for bits 0 and 1 returned %u", eventWaiterFour.result);
	zassert_true(eventWaiterThree.waitedMs < 50LL && eventWaiterFour.waitedMs < 50LL, "a waiter ended by its time-out");
}


ZTEST(vhal_os, test_mutex_not_wait_on_held) {
	notWaitHolder.target = &notWaitMutex;
	notWaitHolder.holdTime = 20ms;
	notWaitHolder.finished = false;
	OS::Rtos::CreateThread(notWaitHolder, OS::ThreadPriority::normal, "holder");
	k_msleep(10);

	int64 start = k_uptime_get();
	bool locked = notWaitMutex.Lock(OS::Mutex::notWait);
	int64 elapsed = k_uptime_get() - start;

	zassert_false(locked, "Lock(notWait) took a mutex held by another thread");
	zassert_true(elapsed < 5LL, "Lock(notWait) took %lld ms", elapsed);

	k_msleep(30);
	zassert_true(notWaitHolder.finished, "the holding thread did not release the mutex");
}


ZTEST(vhal_os, test_mutex_forever_blocks_until_unlock) {
	foreverHolder.target = &foreverMutex;
	foreverHolder.holdTime = 30ms;
	foreverHolder.finished = false;
	OS::Rtos::CreateThread(foreverHolder, OS::ThreadPriority::normal, "holder");
	k_msleep(5);

	int64 requested = k_uptime_get();
	bool locked = foreverMutex.Lock(OS::Mutex::waitForEver);
	int64 acquiredAt = k_uptime_get();
	foreverMutex.UnLock();

	zassert_true(locked, "Lock(waitForEver) returned false");
	zassert_true(acquiredAt >= foreverHolder.releasedAt, "Lock(waitForEver) returned before the other thread unlocked");
	zassert_true(acquiredAt - requested >= 15LL, "Lock(waitForEver) returned after %lld ms, it did not block", acquiredAt - requested);
}


ZTEST(vhal_os, test_mailbox_fifo) {
	OS::MailBox<int, 3> box;
	int first = 1;
	int second = 2;
	int third = 3;
	box.Put(first);
	box.Put(second);
	box.Put(third);

	int received = 0;
	box.Get(received);
	zassert_equal(received, 1, "the first Get returned %d", received);
	box.Get(received);
	zassert_equal(received, 2, "the second Get returned %d", received);
	box.Get(received);
	zassert_equal(received, 3, "the third Get returned %d", received);
}


ZTEST(vhal_os, test_mailbox_not_wait_on_full) {
	OS::MailBox<int, 2> box;
	int first = 1;
	int second = 2;
	int third = 3;
	box.Put(first);
	box.Put(second);

	int64 start = k_uptime_get();
	bool stored = box.Put(third, 0ms);
	int64 elapsed = k_uptime_get() - start;

	zassert_false(stored, "Put on a full mailbox returned true");
	zassert_true(elapsed < 5LL, "Put(0 ms) on a full mailbox took %lld ms", elapsed);
}


ZTEST(vhal_os, test_from_isr_mailbox_put) {
	isrPutResult = false;
	k_timer_start(&mailboxPutTimer, K_MSEC(1), K_NO_WAIT);

	int received = 0;
	bool got = isrBox.Get(received, 100ms);
	zassert_true(got, "Get did not receive the item from the expiry");
	zassert_equal(k_sem_take(&mailboxPutDone, K_MSEC(1000)), 0, "the expiry did not run");
	zassert_true(isrPutResult, "Put from an interrupt returned false");
	zassert_equal(received, 42, "Get returned %d", received);
}


ZTEST(vhal_os, test_from_isr_mutex_lock_refused) {
	isrLockResult = true;
	k_timer_start(&mutexLockTimer, K_MSEC(1), K_NO_WAIT);
	zassert_equal(k_sem_take(&mutexLockDone, K_MSEC(1000)), 0, "the expiry did not run");

	zassert_false(isrLockResult, "Lock from an interrupt returned true");
}


ZTEST(vhal_os, test_from_isr_signal) {
	isrThread.mask = 0b100U;
	isrThread.timeOut = 100ms;
	isrThread.finished = false;
	OS::Rtos::CreateThread(isrThread, OS::ThreadPriority::normal, "isr-signal");
	k_timer_start(&signalTimer, K_MSEC(10), K_NO_WAIT);
	k_msleep(40);

	zassert_true(isrThread.finished, "the waiting thread did not finish");
	zassert_equal(isrThread.received, 0b100U, "the thread returned %u for a signal from an interrupt", isrThread.received);
}


ZTEST(vhal_os, test_timer_handle_auto_reload) {
	tickCount = 0U;
	ticker.interval = 10ms;
	ticker.autoReload = true;
	ticker.onTick = []() {
		tickCount = tickCount + 1U;
	};
	OS::Rtos::CreateThread(ticker, OS::ThreadPriority::normal, "ticker");
	ticker.Start();
	k_msleep(55);
	ticker.Stop();

	zassert_equal(tickCount, 5U, "the auto-reload timer ticked %u times in 55 ms", tickCount);
}


ZTEST(vhal_os, test_critical_section_object) {
	counterExpiries = 0U;
	k_timer_start(&counterTimer, K_MSEC(1), K_MSEC(1));
	k_msleep(3);

	uint32 before = 0U;
	uint32 inside = 0U;
	{
		OS::CriticalSection section;
		before = counterExpiries;
		k_busy_wait(5000U);
		inside = counterExpiries;
	}

	zassert_equal(inside, before, "the timer ran inside an OS::CriticalSection");

	k_msleep(5);
	k_timer_stop(&counterTimer);
	zassert_true(counterExpiries > before, "the timer did not run after the critical section ended");
}
