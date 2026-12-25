#pragma once
// A runner for the tests of the ports under a second thread, on one thread. It knows whether the lock is held: a function given to Call runs with
// the lock held, and so does the condition of Wait. Between two of its steps the lock is free, and the other side runs its step there
// (Callback::Ref), as a second thread would: the step may call the port, and those calls get the lock. A step runs at the start of each Call and
// before each poll of a Wait. A step that calls the port does not run the step again, and a Wait inside a step polls once and asks once.
//
// A call of the runner while the lock is held is a function that calls the runner again, the mistake that would deadlock a mutex that is not
// recursive. The runner reports it as a failure of the test. OwnThread sets HasOwnThread, which a port reads to choose between busy and a wait
// for a shared resolver.
#include <Utilities/Callback/Ref.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <VhalCheck.h>
#include <type_traits>


template <typename InterfaceType, bool OwnThread>
class HoldCheckRunner {
public:
	using StackType = InterfaceType;
	static constexpr bool HasOwnThread = OwnThread;


private:
	InterfaceType& stack;
	Callback::Ref<void()> otherSide;
	bool held = false;
	bool stepping = false;


public:
	HoldCheckRunner(InterfaceType& given, Callback::Ref<void()> step) : stack(given), otherSide(step) {
	}


	template <typename Function>
	auto Call(Function function) {
		Step();
		VHAL_CHECK(!held);
		held = true;
		if constexpr (std::is_void_v<decltype(function(stack))>) {
			function(stack);
			held = false;
		} else {
			auto result = function(stack);
			held = false;
			return result;
		}
	}


	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		uint32 start = stack.Now();
		uint32 limitMs = stepping ? 0U : timeoutMs;
		for (;;) {
			Step();
			VHAL_CHECK(!held);
			held = true;
			stack.Poll();
			bool answer = condition(stack);
			held = false;
			if (answer) {
				return true;
			}

			if (limitMs == 0U || Ticks::Elapsed(stack.Now(), start, limitMs)) {
				return false;
			}
		}
	}


	// True while the lock is held, that is inside a function of Call or a condition of Wait.
	bool Held() const {
		return held;
	}


	// There is no thread to wake: the other side steps at each call and each poll of a wait, so a waiting call sees the change at its next poll.
	void Wake() {
	}


private:
	void Step() {
		if (stepping) {
			return;
		}

		stepping = true;
		otherSide();
		stepping = false;
	}
};
