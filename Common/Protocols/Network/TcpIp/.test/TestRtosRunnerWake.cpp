#include "RtosRunnerSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>


// The wake-up of a waiter by the thread's pass, over a runner with a thread of its own. The thread asks a waiter's question at the end of each pass,
// in the lock, and sets the waiter's bit when the answer is true. The checks are: the answer of a wait is true exactly when its question moved bytes,
// even when the question is asked by the thread around the time-out; a wait that ends at its time-out does not leave a bit set for the next owner; a
// question is not asked after its wait has returned; a waiter whose question stays false is not woken by the traffic of others; a wake ends every
// wait of its waiters at once; and eight waiters and a ninth, which finds no bit, are all answered. A question is an atomic test of the test's own
// flags, so the checks do not depend on the speed of the PC: they compare the answers and the counts with each other.
using namespace RunnerTest;


namespace {


using WakePair = RunnerPair<>;


constexpr std::size_t answerRounds = 1000U;
constexpr std::size_t staleRounds = 200U;
constexpr std::size_t lifetimeRounds = 150U;
constexpr std::size_t timeOutRounds = 8U;
constexpr uint32 ownerTimeoutMs = 300U;
constexpr uint32 longQuestionMs = 1000U;
constexpr uint32 unconcernedWindowMs = 300U;
constexpr uint32 maximumOwnQuestions = 10U;
constexpr uint32 wakeLimitMs = 10000U;
constexpr int64 wakeEndsAtOnceUs = 5000000;


// The question that the lifetime check counts: a question asked after its wait has returned is a late question.
std::atomic<uint32> lateQuestions{ 0U };


// A pair whose server runner has its thread. The pair lives until the program ends, as the threads of the runners do.
WakePair *StartPair() {
	WakePair *pair = new WakePair(false, false);
	VHAL_CHECK_EQ(pair->serverRunner.Start(), ResultStatus::ok);
	return pair;
}


// A thread that sets the flag, and wakes the runner's thread, at the time-out that the owner has published in deadline, a little before or at it, so
// that the question turns true around the time-out. It then waits until the owner has published the next deadline.
void RunProducer(WakePair *pair, std::atomic<bool> *flag, std::atomic<uint32> *deadline, std::atomic<bool> *stop) {
	uint32 round = 0U;
	while (!stop->load()) {
		uint32 target = deadline->load();
		uint32 early = round % 3U;
		while (!stop->load() && static_cast<int32>(pair->server.Now() - target) < -static_cast<int32>(early)) {
			std::this_thread::yield();
		}

		flag->store(true);
		pair->serverRunner.Wake();
		round++;
		while (!stop->load() && deadline->load() == target) {
			std::this_thread::yield();
		}
	}
}


// A thread that wakes the runner's thread over and over, so that the thread makes passes all the time.
void RunPulser(WakePair *pair, std::atomic<bool> *stop) {
	while (!stop->load()) {
		pair->serverRunner.Wake();
		std::this_thread::yield();
	}
}


// The answer of a wait is true exactly when its question moved bytes. The question moves one when the producer has set the flag, and the thread may
// ask it at the end of a pass, around the time-out. A true answer that is lost at the time-out would show as a question that moved while the wait
// returned false.
void AnswerIsNeverLost() {
	WakePair *pair = StartPair();
	std::atomic<bool> flag{ false };
	std::atomic<uint32> moved{ 0U };
	std::atomic<uint32> deadline{ 0U };
	std::atomic<bool> stop{ false };
	std::thread producer(RunProducer, pair, &flag, &deadline, &stop);
	// The passes of the thread run all the time, so that a time-out of the owner falls in a pass, which marks the question true.
	std::thread pulser(RunPulser, pair, &stop);

	for (std::size_t index = 0U; index < answerRounds; index++) {
		uint32 before = moved.load();
		uint32 timeoutMs = 1U + static_cast<uint32>(index % 3U);
		deadline.store(pair->server.Now() + timeoutMs);
		bool answer = pair->serverRunner.Wait(timeoutMs, [&flag, &moved](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			if (flag.exchange(false)) {
				moved.fetch_add(1U);
				return true;
			}

			return false;
		});
		uint32 after = moved.load();
		VHAL_CHECK(answer == (after != before));
	}

	stop.store(true);
	producer.join();
	pulser.join();
}


// The race of a time-out with a pass, made certain: the question of the thread holds the lock for longer than the owner's time-out, and it answers
// true at its end. So the owner's time-out comes while the pass runs, the owner waits for the lock, and it finds the bit set. The answer is true, and
// the bytes moved are counted. A second wait then shows that no bit was left for it: its question stays false, and it ends at its time-out.
void AnswerSurvivesATimeOutInAPass() {
	WakePair *pair = StartPair();
	std::thread::id owner = std::this_thread::get_id();
	std::atomic<bool> flag{ false };
	std::atomic<bool> asked{ false };
	std::atomic<uint32> moved{ 0U };
	std::size_t trueAnswers = 0U;

	for (std::size_t round = 0U; round < timeOutRounds; round++) {
		uint32 before = moved.load();
		asked.store(false);
		// The flag is set after the owner has asked its first question, so that the owner is waiting when the flag comes.
		std::thread setter([pair, &flag, &asked]() {
			while (!asked.load()) {
				std::this_thread::yield();
			}

			flag.store(true);
			pair->serverRunner.Wake();
		});
		bool answer = pair->serverRunner.Wait(ownerTimeoutMs, [&flag, &asked, &moved, owner](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			if (std::this_thread::get_id() == owner) {
				asked.store(true);
			}

			if (!flag.exchange(false)) {
				return false;
			}

			if (std::this_thread::get_id() != owner) {
				std::this_thread::sleep_for(std::chrono::milliseconds(longQuestionMs));
			}

			moved.fetch_add(1U);
			return true;
		});
		setter.join();
		// A round whose flag came after the time-out answers false, and moves nothing: the answer must match the bytes moved in every round.
		if (answer) {
			trueAnswers++;
		}

		VHAL_CHECK(answer == (moved.load() != before));

		uint32 start = pair->server.Now();
		bool second = pair->serverRunner.Wait(10U, [](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			return false;
		});
		uint32 elapsed = pair->server.Now() - start;
		VHAL_CHECK(!second);
		VHAL_CHECK(elapsed >= 10U);
	}

	// The race is the point of the test: most rounds must have had the flag inside the time-out, or the check proves nothing.
	VHAL_CHECK(trueAnswers * 2U >= timeOutRounds);
}


// A wait with a question that stays false ends at its time-out, not earlier. Before it, a wait whose question turns true around its time-out. An
// earlier end of the second wait would come from a bit that the first wait left set for the next owner of the bit.
void NoStaleBitIsLeftForTheNextOwner() {
	WakePair *pair = StartPair();
	std::atomic<bool> flag{ false };
	std::atomic<uint32> deadline{ 0U };
	std::atomic<bool> stop{ false };
	std::thread producer(RunProducer, pair, &flag, &deadline, &stop);

	for (std::size_t index = 0U; index < staleRounds; index++) {
		deadline.store(pair->server.Now() + 1U);
		static_cast<void>(pair->serverRunner.Wait(1U, [&flag](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			return flag.exchange(false);
		}));

		uint32 start = pair->server.Now();
		bool answer = pair->serverRunner.Wait(10U, [](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			return false;
		});
		uint32 elapsed = pair->server.Now() - start;
		VHAL_CHECK(!answer);
		VHAL_CHECK(elapsed >= 10U);
	}

	stop.store(true);
	producer.join();
}


// The thread asks a question only while its wait is in the lock: the question of a wait that has returned is never asked again. The question
// counts a late call, when it runs after its wait has returned. The thread makes passes all the time, so the questions are asked.
void QuestionIsNotAskedAfterItsWait() {
	WakePair *pair = StartPair();
	std::atomic<bool> stop{ false };
	std::thread pulser(RunPulser, pair, &stop);

	for (std::size_t index = 0U; index < lifetimeRounds; index++) {
		std::atomic<bool> *waitReturned = new std::atomic<bool>(false);
		static_cast<void>(pair->serverRunner.Wait(1U + static_cast<uint32>(index % 3U), [waitReturned](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			if (waitReturned->load()) {
				lateQuestions.fetch_add(1U);
			}

			return false;
		}));
		waitReturned->store(true);
	}

	stop.store(true);
	pulser.join();
	VHAL_CHECK_EQ(lateQuestions.load(), 0U);
}


// A waiter whose question stays false is not woken by the traffic of the thread: its own questions are its first one and the one at its time-out.
// Every question that the waiter's own thread asks is counted; the questions of the thread are not.
void UnconcernedWaiterIsNotWoken() {
	WakePair *pair = StartPair();
	std::thread::id owner = std::this_thread::get_id();
	std::atomic<uint32> ownerQuestions{ 0U };
	std::atomic<bool> stop{ false };
	std::thread pulser(RunPulser, pair, &stop);

	bool answer = pair->serverRunner.Wait(unconcernedWindowMs, [owner, &ownerQuestions](ServerStack& stack) -> bool {
		static_cast<void>(stack);
		if (std::this_thread::get_id() == owner) {
			ownerQuestions.fetch_add(1U);
		}

		return false;
	});

	stop.store(true);
	pulser.join();
	VHAL_CHECK(!answer);
	VHAL_CHECK(ownerQuestions.load() <= maximumOwnQuestions);
}


// A wake ends every wait of its waiters at once: three waiters in three threads wait for three flags, and one set of the flags and one wake end
// all of them, long before their time-out.
void WakeEndsEveryWaitAtOnce() {
	WakePair *pair = StartPair();
	std::atomic<bool> go{ false };
	std::atomic<uint32> asked{ 0U };
	std::atomic<uint32> answered{ 0U };
	std::vector<std::thread> waiters;
	for (std::size_t index = 0U; index < 3U; index++) {
		waiters.emplace_back([pair, &go, &asked, &answered]() {
			std::thread::id self = std::this_thread::get_id();
			bool answer = pair->serverRunner.Wait(wakeLimitMs, [&go, &asked, self](ServerStack& stack) -> bool {
				static_cast<void>(stack);
				if (std::this_thread::get_id() == self) {
					asked.fetch_add(1U);
				}

				return go.load();
			});
			if (answer) {
				answered.fetch_add(1U);
			}
		});
	}

	while (asked.load() < 3U) {
		std::this_thread::yield();
	}

	int64 start = MicrosecondsNow();
	go.store(true);
	pair->serverRunner.Wake();
	for (std::thread& waiter : waiters) {
		waiter.join();
	}

	VHAL_CHECK(MicrosecondsNow() - start < wakeEndsAtOnceUs);
	VHAL_CHECK_EQ(answered.load(), 3U);
}


// Eight waiters hold the eight bits, and a ninth finds none: it polls its question, and it is answered as the others are, by the wake of the thread.
void EightWaitersAndANinth() {
	WakePair *pair = StartPair();
	std::atomic<bool> go{ false };
	std::atomic<uint32> asked{ 0U };
	std::atomic<uint32> answered{ 0U };
	std::vector<std::thread> waiters;
	for (std::size_t index = 0U; index < 8U; index++) {
		waiters.emplace_back([pair, &go, &asked, &answered]() {
			std::thread::id self = std::this_thread::get_id();
			bool answer = pair->serverRunner.Wait(wakeLimitMs, [&go, &asked, self](ServerStack& stack) -> bool {
				static_cast<void>(stack);
				if (std::this_thread::get_id() == self) {
					asked.fetch_add(1U);
				}

				return go.load();
			});
			if (answer) {
				answered.fetch_add(1U);
			}
		});
	}

	// Each of the eight has asked its question in the lock, and so holds its bit (the claim is made in the same lock).
	while (asked.load() < 8U) {
		std::this_thread::yield();
	}

	waiters.emplace_back([pair, &go, &answered]() {
		bool answer = pair->serverRunner.Wait(wakeLimitMs, [&go](ServerStack& stack) -> bool {
			static_cast<void>(stack);
			return go.load();
		});
		if (answer) {
			answered.fetch_add(1U);
		}
	});

	go.store(true);
	pair->serverRunner.Wake();
	for (std::thread& waiter : waiters) {
		waiter.join();
	}

	VHAL_CHECK_EQ(answered.load(), 9U);
}


}


int main() {
	AnswerIsNeverLost();
	AnswerSurvivesATimeOutInAPass();
	NoStaleBitIsLeftForTheNextOwner();
	QuestionIsNotAskedAfterItsWait();
	UnconcernedWaiterIsNotWoken();
	WakeEndsEveryWaitAtOnce();
	EightWaitersAndANinth();
	VhalCheck::ExitNow("TestRtosRunnerWake");
}
