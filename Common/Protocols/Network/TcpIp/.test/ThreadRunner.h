#pragma once
// A runner for the tests with real threads: one mutex guards the stack, and a thread of its own polls the stack every millisecond. Call runs its
// function with the mutex held. Wait polls the stack and asks its condition with the mutex held, and it sleeps one millisecond between the
// questions, until the answer holds or the timeout has passed on the stack's clock. HasOwnThread is true, so a port waits for a shared resolver.
//
// The mutex and the thread are the C++ standard library's, the library the host port of the OS layer is built on. The thread ends with the runner,
// which the OS layer's threads do not. A function given to Call must not call the runner: the mutex is not recursive, and a second lock by the
// same thread ends the test with a message.
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>


template <typename InterfaceType>
class ThreadRunner {
public:
	using StackType = InterfaceType;
	static constexpr bool HasOwnThread = true;


private:
	// Locks the mutex of a runner for the length of one call of the runner.
	class Guard {
	public:
		explicit Guard(ThreadRunner& owner) : runner(owner) {
			runner.Enter();
		}


		~Guard() {
			runner.Leave();
		}


		Guard(const Guard&) = delete;
		Guard& operator=(const Guard&) = delete;


	private:
		ThreadRunner& runner;
	};


	InterfaceType& stack;
	std::mutex lock;
	std::atomic<std::thread::id> owner{};
	std::atomic<bool> running{ true };
	std::thread worker;


public:
	explicit ThreadRunner(InterfaceType& given) : stack(given), worker([this]() {
		Run();
	}) {
	}


	~ThreadRunner() {
		running.store(false);
		worker.join();
	}


	ThreadRunner(const ThreadRunner&) = delete;
	ThreadRunner& operator=(const ThreadRunner&) = delete;


	template <typename Function>
	auto Call(Function function) {
		Guard guard(*this);
		return function(stack);
	}


	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		uint32 start = ReadClock();
		for (;;) {
			bool answer = false;
			{
				Guard guard(*this);
				stack.Poll();
				answer = condition(stack);
			}

			if (answer) {
				return true;
			}

			if (timeoutMs == 0U || Ticks::Elapsed(ReadClock(), start, timeoutMs)) {
				return false;
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}


private:
	void Enter() {
		if (owner.load() == std::this_thread::get_id()) {
			std::fputs("ThreadRunner: the runner was called inside one of its calls\n", stderr);
			std::_Exit(3);
		}

		lock.lock();
		owner.store(std::this_thread::get_id());
	}


	void Leave() {
		owner.store(std::thread::id{});
		lock.unlock();
	}


	uint32 ReadClock() {
		Guard guard(*this);
		return stack.Now();
	}


	void Run() {
		while (running.load()) {
			{
				Guard guard(*this);
				stack.Poll();
			}

			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	}
};
