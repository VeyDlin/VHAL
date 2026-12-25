// The model of the wake-up of a waiter on another core (VHAL_RTOS_HOST_MUTEX_WAKE_US, 20000 by the CMake file of this folder). An unlock wakes one
// waiter, and the woken waiter runs on without the port's lock for the model's time before it looks at the mutex again. A thread that locks in
// that time takes the mutex, as it does on FreeRTOS, where the mutex is not handed over. The checks are deterministic: a waiter is started and
// given time to block, the owner unlocks and locks again at once, and the times of the waiter are compared with the model's time.
// - A waiter without a time-out: the owner's lock at once succeeds. The waiter does not get the mutex while the owner keeps it for 60 ms, and it
//   gets it not before the model's time after the owner's last unlock.
// - A waiter with a time-out of 400 ms: it loses the mutex in its wake-up in the same way, and returns false at its time-out, not before 400 ms
//   and no more than 100 ms later.
// The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/Mutex.h>

#include <VhalCheck.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>


namespace {


static_assert(VHAL_RTOS_HOST_MUTEX_WAKE_US == 20000, "The checks of this file are made for a wake-up of 20000 microseconds");


constexpr std::chrono::milliseconds startWaitMs { 50 };
constexpr std::chrono::milliseconds heldMs { 60 };
// The timed waiter must block before the owner unlocks, and its time-out must still be running at the unlock. A time-out that started again at
// the wake-up would end 520 ms after the start of the wait, which is past the slack.
constexpr std::chrono::milliseconds timedStartWaitMs { 100 };
constexpr std::chrono::milliseconds timeOutMs { 400 };
constexpr std::chrono::milliseconds timedHeldMs { 600 };
constexpr std::int64_t wakeUpUs = 20000;
constexpr std::int64_t slackUs = 100000;
constexpr std::chrono::seconds timeLimit { 20 };


// The mutex of one check, and what its waiter records. The waiter writes its times and its result, and sets finished last.
struct Contest {
	OS::Mutex mutex;
	std::atomic<std::int64_t> startUs { 0 };
	std::atomic<std::int64_t> endUs { 0 };
	std::atomic<bool> lockResult { false };
	std::atomic<bool> finished { false };
};


// The time on the steady clock, in microseconds.
std::int64_t NowUs() {
	return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}


// A waiter without a time-out.
void WaitForEver(Contest *contest) {
	contest->startUs.store(NowUs());
	bool got = contest->mutex.Lock(OS::Mutex::waitForEver);
	contest->endUs.store(NowUs());
	contest->lockResult.store(got);
	contest->finished.store(true);
	contest->mutex.UnLock();
}


// A waiter with a time-out of timeOutMs. It returns false when the time-out ends first.
void WaitWithTimeOut(Contest *contest) {
	contest->startUs.store(NowUs());
	bool got = contest->mutex.Lock(timeOutMs);
	contest->endUs.store(NowUs());
	contest->lockResult.store(got);
	contest->finished.store(true);
	if (got) {
		contest->mutex.UnLock();
	}
}


// Waits until the waiter has finished, or the time limit has passed.
bool AwaitFinished(Contest *contest) {
	std::chrono::steady_clock::time_point limit = std::chrono::steady_clock::now() + timeLimit;
	while (!contest->finished.load() && std::chrono::steady_clock::now() < limit) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	return contest->finished.load();
}


// The owner holds the mutex, a waiter without a time-out waits for it, and the owner unlocks and locks at once. The waiter is in its wake-up, so
// the owner's lock succeeds. The owner keeps the mutex for heldMs, and then unlocks for good: the waiter gets it after the model's time.
void CheckAWaiterLosesItsWakeUp() {
	Contest *contest = new Contest();
	VHAL_CHECK(contest->mutex.Lock(OS::Mutex::notWait));

	std::thread waiter(WaitForEver, contest);
	waiter.detach();
	std::this_thread::sleep_for(startWaitMs);
	VHAL_CHECK(!contest->finished.load());

	contest->mutex.UnLock();
	bool relocked = contest->mutex.Lock(OS::Mutex::notWait);
	VHAL_CHECK(relocked);
	std::this_thread::sleep_for(heldMs);
	VHAL_CHECK(!contest->finished.load());

	std::int64_t freedUs = NowUs();
	contest->mutex.UnLock();
	VHAL_CHECK(AwaitFinished(contest));
	VHAL_CHECK(contest->lockResult.load());
	std::int64_t gotUs = contest->endUs.load();
	std::printf("the waiter got the mutex %lld us after the owner's last unlock; the model gives %lld us\n",
		static_cast<long long>(gotUs - freedUs), static_cast<long long>(wakeUpUs));
	VHAL_CHECK(gotUs - freedUs >= wakeUpUs);
}


// The owner holds the mutex, a waiter with a time-out of timeOutMs waits for it, and the owner unlocks and locks again at once. The waiter loses the
// mutex in its wake-up, and the owner keeps the mutex for timedHeldMs, which is longer than the time-out. The waiter returns false at its time-out.
void CheckAWaiterWithATimeOutLosesItsWakeUp() {
	Contest *contest = new Contest();
	VHAL_CHECK(contest->mutex.Lock(OS::Mutex::notWait));

	std::thread waiter(WaitWithTimeOut, contest);
	waiter.detach();
	std::this_thread::sleep_for(timedStartWaitMs);
	VHAL_CHECK(!contest->finished.load());

	contest->mutex.UnLock();
	bool relocked = contest->mutex.Lock(OS::Mutex::notWait);
	VHAL_CHECK(relocked);
	std::this_thread::sleep_for(timedHeldMs);

	VHAL_CHECK(AwaitFinished(contest));
	VHAL_CHECK(!contest->lockResult.load());
	std::int64_t elapsedUs = contest->endUs.load() - contest->startUs.load();
	std::printf("the waiter with a time-out of 400 ms returned after %lld us\n", static_cast<long long>(elapsedUs));
	VHAL_CHECK(elapsedUs >= static_cast<std::int64_t>(timeOutMs.count()) * 1000);
	VHAL_CHECK(elapsedUs <= static_cast<std::int64_t>(timeOutMs.count()) * 1000 + slackUs);
	contest->mutex.UnLock();
}


}


int main() {
	CheckAWaiterLosesItsWakeUp();
	CheckAWaiterWithATimeOutLosesItsWakeUp();
	VhalCheck::ExitNow("TestHostMutexWakeUp");
}
