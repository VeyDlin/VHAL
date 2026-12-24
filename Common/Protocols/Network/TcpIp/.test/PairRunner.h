#pragma once
// A runner for the tests of two stacks on one thread. Each side has its own runner. Call runs its function with its own stack. Wait polls its own
// stack, then runs the step of the other side, then asks its condition, and repeats until the condition holds or the time has passed on the own
// stack's clock. The step of the other side polls the other stack and runs the other application, for example HttpServer::Process(). A step that
// waits through its own runner does not run the step again, so the two sides never recurse.
//
// The step is a named lambda of the test function, held by reference. The test declares the step before the runner and keeps it alive for the
// runner's life. The test owns the clock: the steps advance the simulated time, so a Wait with a timeout ends whether or not the other side answers.
#include <Utilities/Callback/Ref.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>


template <typename InterfaceType>
class PairRunner {
public:
	using StackType = InterfaceType;
	static constexpr bool HasOwnThread = false;


private:
	InterfaceType& stack;
	Callback::Ref<void()> otherSide;
	bool stepping = false;


public:
	PairRunner(InterfaceType& given, Callback::Ref<void()> step) : stack(given), otherSide(step) {
	}


	template <typename Function>
	auto Call(Function function) {
		return function(stack);
	}


	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		uint32 start = stack.Now();
		for (;;) {
			stack.Poll();
			if (!stepping) {
				stepping = true;
				otherSide();
				stepping = false;
			}

			if (condition(stack)) {
				return true;
			}

			if (timeoutMs == 0U || Ticks::Elapsed(stack.Now(), start, timeoutMs)) {
				return false;
			}
		}
	}
};
