// Host tests of OS::Event on the host port: the waits of one thread, the waits of threads on one event with their own bits and time-outs,
// the wake-up of every waiter that a signal satisfies, and the many rounds of two waiters that answer each other. The program ends with
// std::_Exit, because its threads are detached and never end.

#include <Utilities/DataTypes.h>
#include <OS/Event.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>

#include <HostTestSupport.h>
#include <VhalCheck.h>

#include <atomic>
#include <chrono>
#include <cstdint>


using namespace std::chrono_literals;
using HostTest::HostClock;


namespace {


// Waits on a shared event once, with its own bits, time-out and mode, and records what the wait returned and how long it took.
class EventWaiter: public OS::ThreadStatic<512> {
public:
	OS::Event* target = nullptr;
	OS::tEventBits waitBits = 0U;
	std::chrono::milliseconds waitTime = 0ms;
	OS::EventMode mode = OS::EventMode::waitAnyBits;
	std::atomic<OS::tEventBits> result { 0U };
	std::atomic<std::int64_t> waitedMs { -1 };
	std::atomic<bool> finished { false };
	std::atomic<bool> entered { false };

	void Execute() override {
		HostClock::time_point start = HostClock::now();
		entered.store(true);
		OS::tEventBits bits = target->WaitFor(waitTime, waitBits, mode);
		waitedMs.store(HostTest::MillisecondsSince(start));
		result.store(bits);
		finished.store(true);
	}
};


// Waits for its bit on the requests event, then answers on the acknowledgement event, for a number of rounds. A round that does not
// return the bit ends the thread with a failure, so the count of completed rounds shows where it stopped.
class RoundWaiter: public OS::ThreadStatic<512> {
public:
	OS::Event* requests = nullptr;
	OS::Event* acknowledgements = nullptr;
	OS::tEventBits ownBit = 0U;
	int rounds = 0;
	std::atomic<int> completed { 0 };
	std::atomic<bool> finished { false };

	void Execute() override {
		for (int round = 0; round < rounds; round++) {
			OS::tEventBits bits = requests->WaitFor(2000ms, ownBit);
			if (bits != ownBit) {
				break;
			}

			completed.fetch_add(1);
			acknowledgements->Signal(ownBit);
		}
		finished.store(true);
	}
};


EventWaiter lowBitWaiter;
EventWaiter highBitWaiter;
EventWaiter sharedWaiterOne;
EventWaiter sharedWaiterTwo;
EventWaiter allBitsWaiter;
RoundWaiter roundWaiterLow;
RoundWaiter roundWaiterHigh;


void TestAnyAndAllModes() {
	OS::Event event(100ms, 0b11U);

	event.Signal(0b01U);
	VHAL_CHECK_EQ(event.Wait(OS::EventMode::waitAnyBits, 0b11U), 0b01U);

	// Only one of the two bits is set, so the wait for all of them times out. The result is the bit that is set, which is not the mask, and
	// the bit stays for the next wait.
	event.SetTimeout(10ms);
	event.Signal(0b01U);
	HostClock::time_point start = HostClock::now();
	OS::tEventBits partial = event.Wait(OS::EventMode::waitAllBits, 0b11U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 10, HostTest::UpperBoundMs(10));
	VHAL_CHECK(partial != 0b11U);
	VHAL_CHECK_EQ(partial, 0b01U);

	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b01U), 0b01U);

	// With both bits set, the wait for all of them returns at once and consumes both.
	event.Signal(0b11U);
	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b11U, OS::EventMode::waitAllBits), 0b11U);
	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b11U), 0U);
}


void TestTimeOutsOfOneThread() {
	OS::Event event(100ms, 0b1U);

	HostClock::time_point start = HostClock::now();
	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b1U), 0U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 0, HostTest::UpperBoundMs(1));

	start = HostClock::now();
	VHAL_CHECK_EQ(event.WaitFor(1ms, 0b1U), 0U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 1, HostTest::UpperBoundMs(1));

	start = HostClock::now();
	VHAL_CHECK_EQ(event.Wait(OS::EventMode::waitAnyBits, 0b1U), 0U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(start), 100, HostTest::UpperBoundMs(100));
}


// A bit set before the wait is taken at once, and a bit outside the mask stays set.
void TestBitsSetBeforeWait() {
	OS::Event event(100ms, 0b11U);
	event.Signal(0b101U);

	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b100U), 0b100U);
	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b100U), 0U);
	VHAL_CHECK_EQ(event.WaitFor(0ms, 0b001U), 0b001U);
}


// A wait with no time-out ends by the signal from another thread, and the result is the bit that was set.
void TestForeverWaitEndsBySignal() {
	static OS::Event event(100ms, 0b1U);
	sharedWaiterOne.target = &event;
	sharedWaiterOne.waitBits = 0b1000U;
	sharedWaiterOne.waitTime = OS::Mutex::waitForEver;
	sharedWaiterOne.finished.store(false);
	OS::Rtos::CreateThread(sharedWaiterOne, OS::ThreadPriority::normal, "forever");
	OS::Rtos::Sleep(10ms);

	HostClock::time_point signalAt = HostClock::now();
	event.Signal(0b1000U);
	VHAL_CHECK(HostTest::WaitForFlag(sharedWaiterOne.finished, 2000ms));
	VHAL_CHECK_EQ(sharedWaiterOne.result.load(), 0b1000U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(signalAt), 0, HostTest::UpperBoundMs(10));
}


// Two threads wait on one event with their own bits and time-outs. The signal is for the second bit, so that waiter ends at once, and
// the first one ends by its own time-out with no bits.
void TestWaitersWithOwnBitsAndTimeOuts() {
	OS::Event shared(100ms, 0b11U);
	lowBitWaiter.target = &shared;
	lowBitWaiter.waitBits = 0b01U;
	lowBitWaiter.waitTime = 20ms;
	lowBitWaiter.finished.store(false);
	highBitWaiter.target = &shared;
	highBitWaiter.waitBits = 0b10U;
	highBitWaiter.waitTime = 2000ms;
	highBitWaiter.finished.store(false);
	OS::Rtos::CreateThread(lowBitWaiter, OS::ThreadPriority::normal, "low");
	OS::Rtos::CreateThread(highBitWaiter, OS::ThreadPriority::normal, "high");
	OS::Rtos::Sleep(5ms);

	shared.Signal(0b10U);
	VHAL_CHECK(HostTest::WaitForFlag(highBitWaiter.finished, 2000ms));
	VHAL_CHECK(HostTest::WaitForFlag(lowBitWaiter.finished, 2000ms));

	VHAL_CHECK_EQ(highBitWaiter.result.load(), 0b10U);
	HOST_CHECK_TIME(highBitWaiter.waitedMs.load(), 0, HostTest::UpperBoundMs(10));
	VHAL_CHECK_EQ(lowBitWaiter.result.load(), 0U);
	HOST_CHECK_TIME(lowBitWaiter.waitedMs.load(), 20, HostTest::UpperBoundMs(20));
}


// Two threads wait for bits that one signal sets. The first waits for bit 0 and the second for both bits, in the any mode. One signal
// wakes both, and each returns the bits it is given: the first one clears its bit on the way, and the second one still wakes.
void TestOneSignalWakesBothWaiters() {
	OS::Event shared(100ms, 0b11U);
	sharedWaiterOne.target = &shared;
	sharedWaiterOne.waitBits = 0b01U;
	sharedWaiterOne.waitTime = 2000ms;
	sharedWaiterOne.finished.store(false);
	sharedWaiterTwo.target = &shared;
	sharedWaiterTwo.waitBits = 0b11U;
	sharedWaiterTwo.waitTime = 2000ms;
	sharedWaiterTwo.finished.store(false);
	sharedWaiterOne.entered.store(false);
	sharedWaiterTwo.entered.store(false);
	OS::Rtos::CreateThread(sharedWaiterOne, OS::ThreadPriority::normal, "one");
	OS::Rtos::CreateThread(sharedWaiterTwo, OS::ThreadPriority::normal, "two");

	// Both must wait before the signal: the first one clears the bit, so a second one that comes later would wait in vain. The flag is set just
	// before the wait, and the sleep covers the step between the two.
	VHAL_CHECK(HostTest::WaitForFlag(sharedWaiterOne.entered, 10000ms));
	VHAL_CHECK(HostTest::WaitForFlag(sharedWaiterTwo.entered, 10000ms));
	OS::Rtos::Sleep(200ms);

	HostClock::time_point signalAt = HostClock::now();
	shared.Signal(0b01U);
	VHAL_CHECK(HostTest::WaitForFlag(sharedWaiterOne.finished, 2000ms));
	VHAL_CHECK(HostTest::WaitForFlag(sharedWaiterTwo.finished, 2000ms));

	VHAL_CHECK_EQ(sharedWaiterOne.result.load(), 0b01U);
	VHAL_CHECK_EQ(sharedWaiterTwo.result.load(), 0b01U);
	HOST_CHECK_TIME(HostTest::MillisecondsSince(signalAt), 0, HostTest::UpperBoundMs(20));
}


// A wait for all bits ends when the last of them is set, not before.
void TestAllModeEndsOnLastBit() {
	static OS::Event event(100ms, 0b11U);
	allBitsWaiter.target = &event;
	allBitsWaiter.waitBits = 0b11U;
	allBitsWaiter.waitTime = 2000ms;
	allBitsWaiter.mode = OS::EventMode::waitAllBits;
	allBitsWaiter.finished.store(false);
	OS::Rtos::CreateThread(allBitsWaiter, OS::ThreadPriority::normal, "all");

	event.Signal(0b01U);
	OS::Rtos::Sleep(20ms);
	VHAL_CHECK(!allBitsWaiter.finished.load());

	event.Signal(0b10U);
	VHAL_CHECK(HostTest::WaitForFlag(allBitsWaiter.finished, 2000ms));
	VHAL_CHECK_EQ(allBitsWaiter.result.load(), 0b11U);
}


// Two waiters answer each other for many rounds. Each round, one signal sets both bits, and each waiter must wake for its own bit. A
// lost wake-up or a waiter that ends by its time-out would stop the rounds short.
void TestManyRoundsOfTwoWaiters() {
	static constexpr int rounds = 300;
	static OS::Event requests(100ms, 0b11U);
	static OS::Event acknowledgements(100ms, 0b11U);

	roundWaiterLow.requests = &requests;
	roundWaiterLow.acknowledgements = &acknowledgements;
	roundWaiterLow.ownBit = 0b01U;
	roundWaiterLow.rounds = rounds;
	roundWaiterLow.completed.store(0);
	roundWaiterLow.finished.store(false);
	roundWaiterHigh.requests = &requests;
	roundWaiterHigh.acknowledgements = &acknowledgements;
	roundWaiterHigh.ownBit = 0b10U;
	roundWaiterHigh.rounds = rounds;
	roundWaiterHigh.completed.store(0);
	roundWaiterHigh.finished.store(false);
	OS::Rtos::CreateThread(roundWaiterLow, OS::ThreadPriority::normal, "low-round");
	OS::Rtos::CreateThread(roundWaiterHigh, OS::ThreadPriority::normal, "high-round");

	int answered = 0;
	for (int round = 0; round < rounds; round++) {
		requests.Signal(0b11U);
		if (acknowledgements.WaitFor(2000ms, 0b11U, OS::EventMode::waitAllBits) != 0b11U) {
			break;
		}

		answered++;
	}

	VHAL_CHECK(HostTest::WaitForFlag(roundWaiterLow.finished, 2000ms));
	VHAL_CHECK(HostTest::WaitForFlag(roundWaiterHigh.finished, 2000ms));
	VHAL_CHECK_EQ(answered, rounds);
	VHAL_CHECK_EQ(roundWaiterLow.completed.load(), rounds);
	VHAL_CHECK_EQ(roundWaiterHigh.completed.load(), rounds);
}


}


int main() {
	TestAnyAndAllModes();
	TestTimeOutsOfOneThread();
	TestBitsSetBeforeWait();
	TestForeverWaitEndsBySignal();
	TestWaitersWithOwnBitsAndTimeOuts();
	TestOneSignalWakesBothWaiters();
	TestAllModeEndsOnLastBit();
	TestManyRoundsOfTwoWaiters();

	VhalCheck::ExitNow("TestHostEvents");
}
