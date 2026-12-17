#include <VHAL.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include <zephyr/ztest.h>


// The expiry functions run in interrupt context. Each one records what it saw and gives a semaphore, so the test thread can wait
// for it without sleeping in an interrupt.
K_SEM_DEFINE(delayDone, 0, 1);
K_SEM_DEFINE(interruptDone, 0, 1);


namespace {


volatile bool delayInInterrupt = false;
volatile bool delayReturned = false;
volatile bool interruptRecorded = false;
volatile uint32 counterExpiries = 0;


// Calls System::DelayMs from an expiry. The thread must see that the wait returned, and that the call ran in an interrupt.
void DelayExpiry([[maybe_unused]] struct k_timer* timer) {
	delayInInterrupt = k_is_in_isr();
	System::DelayMs(2U);
	delayReturned = true;
	k_sem_give(&delayDone);
}


void InterruptExpiry([[maybe_unused]] struct k_timer* timer) {
	interruptRecorded = System::IsInterrupt();
	k_sem_give(&interruptDone);
}


void CounterExpiry([[maybe_unused]] struct k_timer* timer) {
	counterExpiries = counterExpiries + 1U;
}


K_TIMER_DEFINE(delayTimer, DelayExpiry, nullptr);
K_TIMER_DEFINE(interruptTimer, InterruptExpiry, nullptr);
K_TIMER_DEFINE(counterTimer, CounterExpiry, nullptr);


}


// The suite's setup, run once before the first test. A VHAL application calls System::Init from Bsp::Init; the tests need the same
// start-up, which sets the delay handle that DelayMs uses in a thread and in an interrupt.
void* SuiteSetup() {
	System::Init();
	return nullptr;
}


ZTEST_SUITE(vhal_system, nullptr, SuiteSetup, nullptr, nullptr, nullptr);


// A sleep is rounded up to whole kernel ticks, which are 10 ms on native_sim and about 0.03 ms on the nRF52840. So the VHAL clock is
// checked against the kernel's uptime read around it, not against a fixed window: it must advance by at least the sleep, and by no
// more than the uptime did. A clock in the wrong unit (ticks instead of milliseconds) fails the upper bound.
ZTEST(vhal_system, test_get_ms_advances) {
	int64 uptimeStart = k_uptime_get();
	uint64 start = System::GetMs();
	k_msleep(100);
	uint64 elapsed = System::GetMs() - start;
	int64 uptimeElapsed = k_uptime_get() - uptimeStart;

	zassert_true(elapsed >= 100ULL, "GetMs advanced by %llu ms over a 100 ms sleep", elapsed);
	zassert_true(elapsed <= static_cast<uint64>(uptimeElapsed), "GetMs advanced by %llu ms, the uptime by %lld ms", elapsed, uptimeElapsed);
}


ZTEST(vhal_system, test_get_tick32_follows_uptime) {
	uint32 uptimeStart = k_uptime_get_32();
	uint32 start = System::GetTick32();
	k_msleep(20);
	uint32 elapsed = System::GetTick32() - start;
	uint32 uptimeElapsed = k_uptime_get_32() - uptimeStart;

	zassert_true(elapsed >= 20U, "GetTick32 advanced by %u ms over a 20 ms sleep", elapsed);
	zassert_true(elapsed <= uptimeElapsed, "GetTick32 advanced by %u ms, the uptime by %u ms", elapsed, uptimeElapsed);
}


ZTEST(vhal_system, test_delay_ms_in_thread) {
	int64 start = k_uptime_get();
	System::DelayMs(50U);
	int64 elapsed = k_uptime_get() - start;

	zassert_true(elapsed >= 50, "DelayMs(50) took %lld ms", elapsed);
}


ZTEST(vhal_system, test_delay_ms_in_isr) {
	delayInInterrupt = false;
	delayReturned = false;

	k_timer_start(&delayTimer, K_MSEC(1), K_NO_WAIT);
	zassert_equal(k_sem_take(&delayDone, K_MSEC(1000)), 0, "the expiry did not run");

	zassert_true(delayInInterrupt, "the expiry ran outside an interrupt");
	zassert_true(delayReturned, "DelayMs did not return in the expiry");
}


ZTEST(vhal_system, test_delay_us) {
	uint32 frequency = sys_clock_hw_cycles_per_sec();
	uint32 start = k_cycle_get_32();
	System::DelayUs(500U);
	uint32 elapsed = k_cycle_get_32() - start;
	uint64 required = 500ULL * frequency / 1000000ULL;

	zassert_true(elapsed >= required, "DelayUs(500) took %u cycles, at least %llu were needed", elapsed, required);
}


ZTEST(vhal_system, test_is_interrupt) {
	zassert_false(System::IsInterrupt(), "IsInterrupt is true in the test thread");

	interruptRecorded = false;
	k_timer_start(&interruptTimer, K_MSEC(1), K_NO_WAIT);
	zassert_equal(k_sem_take(&interruptDone, K_MSEC(1000)), 0, "the expiry did not run");

	zassert_true(interruptRecorded, "IsInterrupt is false inside a timer expiry");
}


ZTEST(vhal_system, test_critical_section_nests) {
	counterExpiries = 0;
	k_timer_start(&counterTimer, K_MSEC(1), K_MSEC(1));
	k_msleep(5);

	System::CriticalSection(true);
	System::CriticalSection(true);
	System::CriticalSection(false);

	uint32 before = counterExpiries;
	k_busy_wait(5000U);
	uint32 after = counterExpiries;
	zassert_equal(after, before, "the timer ran while a section was still open");

	System::CriticalSection(false);
	k_msleep(5);
	k_timer_stop(&counterTimer);

	zassert_true(counterExpiries > after, "the timer did not run after the outermost section closed");
}


#if !defined(CONFIG_BOARD_NATIVE_SIM)
ZTEST(vhal_system, test_device_id) {
	System::DeviceId id = System::GetDeviceId();
	bool anyNonZero = false;

	for (uint8 byte : id.bytes) {
		if (byte != 0U) {
			anyNonZero = true;
		}
	}

	zassert_true(anyNonZero, "the device id is all zeros");
}
#endif
