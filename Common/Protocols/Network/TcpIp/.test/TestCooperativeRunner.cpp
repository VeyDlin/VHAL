#include "InterfaceTestSupport.h"
#include "TickingClock.h"
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The cooperative runner: Call runs a function on the stack and returns its result, and Wait polls the stack and asks a condition until the
// condition holds or the timeout has passed on the interface's clock. The clock of these tests moves one millisecond at each reading, so that
// a wait with a timeout ends, and it is started near the top of the 32-bit range for the wrap.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildRunnerStack() {
	return TcpIp::InterfaceBuilder().Clock<&TickingNowMs>();
}


using RunnerStack = TcpIp::Interface<&BuildRunnerStack>;


}


// Call gives the function the stack the runner was built on, and returns the function's result.
static void CallRunsTheFunctionOnTheStackAndReturnsItsResult() {
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	bool sameStack = runner.Call([&stack](RunnerStack& given) -> bool {
		return &given == &stack;
	});
	VHAL_CHECK(sameStack);

	uint32 value = runner.Call([](RunnerStack& given) -> uint32 {
		static_cast<void>(given);
		return 42U;
	});
	VHAL_CHECK_EQ(value, 42U);
}


// A zero timeout is one poll and one question: the condition is asked once, its false answer is returned, and no time is waited for.
static void WaitWithZeroTimeoutAsksOnceAndReturnsItsAnswer() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	uint32 asked = 0U;
	bool answer = runner.Wait(0U, [&asked](RunnerStack& given) -> bool {
		static_cast<void>(given);
		asked++;
		return false;
	});
	VHAL_CHECK(!answer);
	VHAL_CHECK_EQ(asked, 1U);
}


// The wait polls before it asks: a frame in the link's receive queue is taken by the poll, so the condition sees the queue empty at once.
static void WaitPollsTheStackBeforeItAsks() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	std::array<uint8, 60> frame = ArpReplyFrame(macB, addressB, macA, addressA);
	VHAL_CHECK(link.Inject(frame) == ResultStatus::ok);
	VHAL_CHECK_EQ(link.QueuedCount(), 1U);

	bool drained = runner.Wait(0U, [&link](RunnerStack& given) -> bool {
		static_cast<void>(given);
		return link.QueuedCount() == 0U;
	});
	VHAL_CHECK(drained);
}


// The wait returns true at the first answer that holds, and it has asked the condition that many times.
static void WaitReturnsTrueAtTheFirstAnswerThatHolds() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	uint32 asked = 0U;
	bool answer = runner.Wait(5000U, [&asked](RunnerStack& given) -> bool {
		static_cast<void>(given);
		asked++;
		return asked == 3U;
	});
	VHAL_CHECK(answer);
	VHAL_CHECK_EQ(asked, 3U);
}


// A condition that never holds ends at the timeout, which passes on the interface's clock, and the wait returns false.
static void WaitReturnsFalseOnlyAfterTheTimeoutHasPassed() {
	tickingNowMs = 1000U;
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	uint32 start = tickingNowMs;
	bool answer = runner.Wait(50U, [](RunnerStack& given) -> bool {
		static_cast<void>(given);
		return false;
	});
	VHAL_CHECK(!answer);
	VHAL_CHECK(tickingNowMs - start >= 50U);
}


// The deadline holds across the wrap of the 32-bit clock: the wait starts 256 ms before the wrap and runs for 512 ms.
static void WaitDeadlineHoldsAcrossTheClockWrap() {
	tickingNowMs = 0xFFFFFF00U;
	SimulatedLink link(macA);
	RunnerStack stack(link);
	CooperativeRunner<RunnerStack> runner(stack);

	uint32 start = tickingNowMs;
	bool answer = runner.Wait(512U, [](RunnerStack& given) -> bool {
		static_cast<void>(given);
		return false;
	});
	VHAL_CHECK(!answer);
	VHAL_CHECK(tickingNowMs - start >= 512U);
	VHAL_CHECK(tickingNowMs < start);
}


// A stack whose clock moves 1 ms at each poll, and which counts its polls.
struct PollingStack {
	uint32 now = 0U;
	uint32 polls = 0U;

	uint32 Now() const {
		return now;
	}

	void Poll() {
		now++;
		polls++;
	}
};


// A wait of 5 ms on a stack that moves 1 ms per poll polls five times and ends at the timeout, not one poll after it (Wait, the Elapsed check).
static void WaitEndsAtItsTimeoutAndNotAfter() {
	PollingStack stack;
	CooperativeRunner<PollingStack> runner(stack);
	bool answer = runner.Wait(5U, [](PollingStack& given) -> bool {
		static_cast<void>(given);
		return false;
	});
	VHAL_CHECK(!answer);
	VHAL_CHECK_EQ(stack.polls, 5U);
}


int main() {
	WaitEndsAtItsTimeoutAndNotAfter();
	CallRunsTheFunctionOnTheStackAndReturnsItsResult();
	WaitWithZeroTimeoutAsksOnceAndReturnsItsAnswer();
	WaitPollsTheStackBeforeItAsks();
	WaitReturnsTrueAtTheFirstAnswerThatHolds();
	WaitReturnsFalseOnlyAfterTheTimeoutHasPassed();
	WaitDeadlineHoldsAcrossTheClockWrap();
	return VhalCheck::Finish("TestCooperativeRunner");
}
