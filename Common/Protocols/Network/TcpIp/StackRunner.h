#pragma once
// The contract of a runner: the only way a socket port reaches a TcpIp::Interface. A runner has the type of the stack it runs (StackType) and two
// functions.
// - Call(function) runs function(stack) with the stack held, and returns what the function returns. The function may read and change the stack,
//   and it must not keep a reference to the stack or to anything in it past its return.
// - Wait(timeoutMs, condition) polls the stack, asks condition(stack) and repeats until the condition answers true or timeoutMs has passed on the
//   stack's clock. It returns the last answer of the condition. A timeout of 0 is one poll and one question. The condition runs with the stack
//   held, like a function of Call, and it may change the stack, as a function of Call may: a socket port sends or receives in it. A runner may ask
//   the condition again after a poll, so a condition that moves data answers true at once, and one that moves nothing answers false. A runner with a
//   thread of its own may ask the condition in that thread, with the lock of the stack held: then the condition is short and calls no runner.
// A port keeps no reference into the stack. It keeps the runner, and it reaches the stack only through Call and Wait, so a runner that takes a
// lock around each call, and waits on an event between polls, can take the place of the cooperative one without a change of the port.
// HasOwnThread is a static bool: true when the runner runs the stack in a thread of its own (RtosRunner), false when the caller's task does
// it (CooperativeRunner). A port reads it where the two differ, such as a name that another thread is resolving. With HasOwnThread, Wait
// asks its condition and the runner's thread polls the stack, so the polls of Wait are the thread's. A runner with HasOwnThread true also has
// Wake(): it makes the thread's pass now, so that every waiting call asks its condition again. A port calls Wake() after a Close(), so the
// wait ends at once and not at the next pass of the thread.
#include <Utilities/DataTypes.h>
#include <concepts>


template <typename RunnerType>
concept StackRunner = requires(RunnerType& runner) {
	typename RunnerType::StackType;
	static_cast<bool>(RunnerType::HasOwnThread);
	runner.Call([](typename RunnerType::StackType& stack) -> uint8 {
		static_cast<void>(stack);
		return 0U;
	});
	runner.Wait(static_cast<uint32>(0U), [](typename RunnerType::StackType& stack) -> bool {
		static_cast<void>(stack);
		return true;
	});
} && (!RunnerType::HasOwnThread || requires(RunnerType& runner) {
	runner.Wake();
});
