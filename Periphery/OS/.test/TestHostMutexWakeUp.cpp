// The model of the wake-up of a waiter on another core (VHAL_RTOS_HOST_MUTEX_WAKE_US, set to 50 by the CMake file of this folder), with no gate:
// two plain threads and one mutex. The hog locks again at once after each unlock. The waiter waits for the mutex, and the model lets it look
// again only after its wake-up time, so the hog keeps it out for many rounds. The test counts the rounds of the hog before the waiter takes the
// mutex. The program ends with std::_Exit, because its threads are detached.

#include <Utilities/DataTypes.h>
#include <OS/Mutex.h>
#include <OS/Rtos.h>

#include <VhalCheck.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>


namespace {


constexpr std::uint64_t startRounds = 100U;
constexpr std::uint64_t roundLimit = 2000000U;
// Measured on Windows over three runs: 7669, 22424 and 30372 rounds; under the sanitizers 149 and 283. A control run with the macro at 0 in the
// container gave 1084 to 2607 rounds, the same size as with 50 (852 to 6893): the test shows that a hog keeps a waiter out, and it does not
// show the model. The bound is a count that the sanitizers pass.
constexpr std::uint64_t minimumRoundsBeforeTheWaiter = 100U;
constexpr std::chrono::seconds timeLimit { 20 };


struct Contest {
	OS::Mutex mutex;
	std::atomic<std::uint64_t> rounds { 0U };
	std::atomic<bool> taken { false };
	std::uint64_t roundsWhenTaken = 0U;
};


void Hog(Contest *contest) {
	while (!contest->taken.load() && contest->rounds.load() < roundLimit) {
		contest->mutex.Lock(OS::Mutex::waitForEver);
		contest->rounds++;
		contest->mutex.UnLock();
	}
}


void Waiter(Contest *contest) {
	contest->mutex.Lock(OS::Mutex::waitForEver);
	contest->roundsWhenTaken = contest->rounds.load();
	contest->taken.store(true);
	contest->mutex.UnLock();
}


}


int main() {
	Contest *contest = new Contest();
	std::thread hog(Hog, contest);
	hog.detach();
	while (contest->rounds.load() < startRounds) {
		std::this_thread::yield();
	}

	std::thread waiter(Waiter, contest);
	waiter.detach();

	std::chrono::steady_clock::time_point limit = std::chrono::steady_clock::now() + timeLimit;
	while (!contest->taken.load() && std::chrono::steady_clock::now() < limit) {
		std::this_thread::yield();
	}

	VHAL_CHECK(contest->taken.load());
	std::uint64_t before = contest->roundsWhenTaken - startRounds;
	std::printf("the waiter took the mutex after %llu rounds of the hog\n", static_cast<unsigned long long>(before));
	VHAL_CHECK(before >= minimumRoundsBeforeTheWaiter);

	VhalCheck::ExitNow("TestHostMutexWakeUp");
}
