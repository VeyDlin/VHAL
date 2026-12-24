#include "HoldCheckRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <string_view>


// Two ports that resolve through one resolver, on one thread. The resolver is a duck type of DnsClient with fixed answers, and it finishes a
// resolution after a number of polls, so the test decides when the first port's resolution ends. The step of the runner is the other thread: it
// polls the resolver, or only the stack. A port whose resolver is busy with another port's name answers busy with a runner that has no thread
// of its own, and waits for its turn with one that has. It cancels only its own resolution, and only when its own deadline has passed.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildDnsSharingStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).ArpPending(2U);
}


using DnsSharingStack = TcpIp::Interface<&BuildDnsSharingStack>;
using CooperativeLikeRunner = HoldCheckRunner<DnsSharingStack, false>;
using ThreadedLikeRunner = HoldCheckRunner<DnsSharingStack, true>;


// The fixed answers of the names of the test. A name that is not listed is not answered.
Ipv4Address AnswerFor(std::string_view name) {
	if (name == "alpha") {
		return Ipv4Address(10, 0, 0, 1);
	}

	if (name == "beta") {
		return Ipv4Address(10, 0, 0, 2);
	}

	return Ipv4Address(10, 0, 0, 3);
}


class FakeResolver {
private:
	TcpIp::DnsState state = TcpIp::DnsState::idle;
	Ipv4Address answer;
	uint32 pollsLeft = 0U;
	uint32 pollsNeeded = 0U;
	uint32 cancels = 0U;


public:
	void SetPollsNeeded(uint32 polls) {
		pollsNeeded = polls;
	}


	ResultStatus Start(std::string_view host) {
		if (state == TcpIp::DnsState::resolving) {
			return ResultStatus::busy;
		}

		answer = AnswerFor(host);
		pollsLeft = pollsNeeded;
		state = TcpIp::DnsState::resolving;
		return ResultStatus::ok;
	}


	void Poll() {
		if (state != TcpIp::DnsState::resolving) {
			return;
		}

		if (pollsLeft > 0U) {
			pollsLeft--;
			return;
		}

		state = TcpIp::DnsState::finished;
	}


	TcpIp::DnsState GetState() const {
		return state;
	}


	Result<Ipv4Address> GetResult() const {
		if (state != TcpIp::DnsState::finished) {
			return ResultStatus::notReady;
		}

		return answer;
	}


	void Cancel() {
		if (state == TcpIp::DnsState::resolving) {
			state = TcpIp::DnsState::idle;
			cancels++;
		}
	}


	uint32 Cancels() const {
		return cancels;
	}
};


SocketAdapter::Parameters ParametersWithTimeout(uint32 connectTimeoutMs) {
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = connectTimeoutMs;
	return parameters;
}


}


// A name is started by the first port, and the second port asks for another name while it runs. With a runner that has no thread of its own the
// second port gets busy at once, and the first resolution goes on untouched.
static void SecondNameIsBusyAtOnceWithoutAThread() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	DnsSharingStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	auto step = [&stack]() {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
	};
	CooperativeLikeRunner runner(stack, step);
	FakeResolver resolver;
	resolver.SetPollsNeeded(5U);
	SocketPort<CooperativeLikeRunner, FakeResolver> first(runner, resolver);
	SocketPort<CooperativeLikeRunner, FakeResolver> second(runner, resolver);
	VHAL_CHECK_EQ(first.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);
	VHAL_CHECK_EQ(second.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(resolver.Start("alpha"), ResultStatus::ok);
	Result<Ipv4Address> refused = second.Resolve("beta");
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK_EQ(refused.Error(), ResultStatus::busy);
	VHAL_CHECK(resolver.GetState() == TcpIp::DnsState::resolving);
	VHAL_CHECK_EQ(resolver.Cancels(), 0U);
}


// With a runner that has a thread of its own, the second port waits for the first resolution, and the other thread polls the resolver until it
// ends. Then the second port starts its own name and gets its answer. Nothing is cancelled.
static void SecondNameWaitsForItsTurn() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	DnsSharingStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	FakeResolver resolver;
	resolver.SetPollsNeeded(3U);
	auto step = [&stack, &resolver]() {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
		resolver.Poll();
	};
	ThreadedLikeRunner runner(stack, step);
	SocketPort<ThreadedLikeRunner, FakeResolver> second(runner, resolver);
	VHAL_CHECK_EQ(second.SetParameters(ParametersWithTimeout(1000U)), ResultStatus::ok);

	VHAL_CHECK_EQ(resolver.Start("alpha"), ResultStatus::ok);
	Result<Ipv4Address> answer = second.Resolve("beta");
	VHAL_CHECK(answer.IsOk());
	VHAL_CHECK(answer.Value() == AnswerFor("beta"));
	VHAL_CHECK_EQ(resolver.Cancels(), 0U);
}


// The second port waits for a resolution that does not end, and its own deadline passes first. It returns timeout, and it does not cancel the
// resolution of the first port, which is still running.
static void WaitForATurnEndsAtTheDeadlineWithoutCancelling() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	DnsSharingStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	FakeResolver resolver;
	resolver.SetPollsNeeded(1000000U);
	auto step = [&stack]() {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
	};
	ThreadedLikeRunner runner(stack, step);
	SocketPort<ThreadedLikeRunner, FakeResolver> second(runner, resolver);
	VHAL_CHECK_EQ(second.SetParameters(ParametersWithTimeout(30U)), ResultStatus::ok);

	VHAL_CHECK_EQ(resolver.Start("alpha"), ResultStatus::ok);
	Result<Ipv4Address> answer = second.Resolve("beta");
	VHAL_CHECK(answer.IsErr());
	VHAL_CHECK_EQ(answer.Error(), ResultStatus::timeout);
	VHAL_CHECK(resolver.GetState() == TcpIp::DnsState::resolving);
	VHAL_CHECK_EQ(resolver.Cancels(), 0U);
}


// A port's own resolution that passes its deadline is cancelled, so the resolver is idle for the next name.
static void OwnResolutionIsCancelledAtItsDeadline() {
	simulatedNowMs = 1000U;
	SimulatedLink link(macA);
	DnsSharingStack stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	FakeResolver resolver;
	resolver.SetPollsNeeded(1000000U);
	auto step = [&stack]() {
		simulatedNowMs = simulatedNowMs + 1U;
		stack.Poll();
	};
	ThreadedLikeRunner runner(stack, step);
	SocketPort<ThreadedLikeRunner, FakeResolver> port(runner, resolver);
	VHAL_CHECK_EQ(port.SetParameters(ParametersWithTimeout(30U)), ResultStatus::ok);

	Result<Ipv4Address> answer = port.Resolve("gamma");
	VHAL_CHECK(answer.IsErr());
	VHAL_CHECK_EQ(answer.Error(), ResultStatus::timeout);
	VHAL_CHECK(resolver.GetState() == TcpIp::DnsState::idle);
	VHAL_CHECK_EQ(resolver.Cancels(), 1U);
}


int main() {
	SecondNameIsBusyAtOnceWithoutAThread();
	SecondNameWaitsForItsTurn();
	WaitForATurnEndsAtTheDeadlineWithoutCancelling();
	OwnResolutionIsCancelledAtItsDeadline();
	return VhalCheck::Finish("TestSocketPortDnsSharing");
}
