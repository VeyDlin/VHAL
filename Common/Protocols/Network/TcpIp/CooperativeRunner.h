#pragma once
// The runner of one task with no RTOS: the blocking calls of the socket ports poll the stack themselves, as DatagramPort does. It has no thread
// and no lock, so Poll() must not run from two threads, and the caller's loop is the only thing that runs the stack. It meets the contract of
// StackRunner.h: Call runs its function at once, and Wait polls the stack and asks its condition until the answer holds or the timeout has passed
// on the interface's clock. The timeout is compared with the difference of two clock readings, so it holds across the wrap of the clock.
#include <Protocols/Network/TcpIp/StackRunner.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>


template <typename InterfaceType>
class CooperativeRunner {
public:
	using StackType = InterfaceType;
	// No thread of its own: a port that finds a shared resolver busy answers busy at once.
	static constexpr bool HasOwnThread = false;


private:
	InterfaceType& stack;


public:
	explicit CooperativeRunner(InterfaceType& given) : stack(given) {
	}


	// Runs function with the stack, and returns its result.
	template <typename Function>
	auto Call(Function function) {
		return function(stack);
	}


	// Polls the stack, then asks condition. It repeats until the answer is true, or until timeoutMs has passed on the stack's clock, and then it
	// returns the last answer. Zero asks once after one poll.
	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		uint32 start = stack.Now();
		for (;;) {
			stack.Poll();
			if (condition(stack)) {
				return true;
			}

			if (timeoutMs == 0U || Ticks::Elapsed(stack.Now(), start, timeoutMs)) {
				return false;
			}
		}
	}
};
