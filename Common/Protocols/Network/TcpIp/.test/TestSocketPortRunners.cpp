#include "ScriptedPeerLink.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/DnsClient.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>


// The socket port over a runner that does what the world does between two calls: it polls the stack at random moments or not at all, and the
// peer or the network acts at random, with reset, FIN, data, silence and an address change. Each run opens, reads, writes, closes and opens again,
// and every call must end at its timeout plus one step of the runner. The peer's data is checked byte for byte when only benign events happen.
// The steps of a wait advance the simulated clock by one to maxStepMs, so a wait with a timeout always ends.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildFuzzStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).Udp(2U).ArpPending(2U);
}


using FuzzStack = TcpIp::Interface<&BuildFuzzStack>;


constexpr uint32 maxStepMs = 4U;
constexpr uint32 connectTimeoutMs = 1000U;
constexpr uint32 ioTimeoutMs = 300U;
constexpr uint32 peerDataLimit = 1000U;
constexpr uint32 writeSize = 200U;
constexpr uint32 dataRunRounds = 3U;

// The events of the peer and the network, as bits of a policy.
constexpr uint32 actionSilence = 0x01U;
constexpr uint32 actionData = 0x02U;
constexpr uint32 actionFin = 0x04U;
constexpr uint32 actionReset = 0x08U;
constexpr uint32 actionWindow = 0x10U;
constexpr uint32 actionAddress = 0x20U;
constexpr uint32 everyAction = 0x3FU;
constexpr uint32 benignActions = actionSilence | actionData;


// What the world does at each step of the runner: whether it polls the stack, and whether the peer or the network acts, with which events.
struct Policy {
	uint32 pollPercent = 100U;
	uint32 actPercent = 0U;
	uint32 actions = 0U;
};


// The bytes of the peer's stream and of the client's writes: each is a function of its position, so a wrong byte shows.
inline uint8 PeerByte(uint32 index) {
	return static_cast<uint8>((index * 13U + 5U) & 0xFFU);
}


inline uint8 ClientByte(uint32 index) {
	return static_cast<uint8>((index * 7U + 3U) & 0xFFU);
}


// The peer's answers to the client's segments: the SYN gets its SYN,ACK, and every byte the client sends is kept in captured and acknowledged.
std::array<uint8, 4096> captured{};
uint32 capturedLength = 0U;


void AcknowledgeAll(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
		return;
	}

	for (std::size_t index = 0U; index < seen.data.size() && capturedLength < captured.size(); index++) {
		captured[capturedLength] = seen.data[index];
		capturedLength++;
	}

	if (!seen.data.empty() || (seen.flags & tcpFin) != 0U) {
		peer.Reply(tcpAck, {});
	}
}


void ResetPeerState() {
	capturedLength = 0U;
	simulatedNowMs = 1000U;
}


// A small generator of the runner's choices. The seed fixes a run, so a failure can be replayed.
class RandomSource {
private:
	uint32 state;


public:
	explicit RandomSource(uint32 seed) : state(seed == 0U ? 1U : seed) {
	}


	uint32 Next() {
		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		return state;
	}


	// True with the given chance, in percent.
	bool Percent(uint32 chance) {
		return Next() % 100U < chance;
	}


	uint32 Below(uint32 bound) {
		return Next() % bound;
	}
};


// The runner of the runs. Each call and each step of a wait first lets the world act. A poll of the stack happens with the policy's chance, and
// an act with its own chance, one event of the policy's actions. The peer's data goes out only while dataAllowed is set.
class ChaosRunner {
public:
	using StackType = FuzzStack;
	static constexpr bool HasOwnThread = false;


private:
	FuzzStack& stack;
	ScriptedPeerLink& peer;
	RandomSource chance;
	Policy policy;
	bool dataAllowed = false;
	bool addressMoved = false;
	bool stopNextWait = false;
	uint32 peerSent = 0U;


public:
	ChaosRunner(FuzzStack& givenStack, ScriptedPeerLink& givenPeer, uint32 seed, Policy givenPolicy) : stack(givenStack), peer(givenPeer), chance(seed), policy(givenPolicy) {
	}


	template <typename Function>
	auto Call(Function function) {
		Step();
		return function(stack);
	}


	// Polls and asks, until the answer holds or timeoutMs has passed. A stopped wait answers false at once, without a poll.
	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		if (stopNextWait) {
			stopNextWait = false;
			return false;
		}

		uint32 start = stack.Now();
		for (;;) {
			Step();
			if (condition(stack)) {
				return true;
			}

			if (timeoutMs == 0U || Ticks::Elapsed(stack.Now(), start, timeoutMs)) {
				return false;
			}

			simulatedNowMs = simulatedNowMs + 1U + chance.Below(maxStepMs);
		}
	}


	void SetPolicy(Policy given) {
		policy = given;
	}


	void SetDataAllowed(bool allowed) {
		dataAllowed = allowed;
	}


	void StopNextWait() {
		stopNextWait = true;
	}


	// The network as a test wants it before it checks the end: no more acts, the peer's window open, and the stack at addressA.
	void Calm() {
		policy = Policy{ 100U, 0U, 0U };
		peer.SetWindow(65535U);
		if (addressMoved) {
			MoveAddress();
		}
	}


	// Moves the stack to the other address and back at each call, as a network that changes the address of the host does.
	void MoveAddress() {
		addressMoved = !addressMoved;
		static_cast<void>(stack.SetAddress(addressMoved ? addressX : addressA, netmask24, noAddress));
	}


private:
	void Step() {
		if (chance.Percent(policy.pollPercent)) {
			stack.Poll();
		}

		if (policy.actPercent != 0U && chance.Percent(policy.actPercent)) {
			Act();
		}
	}


	void Act() {
		const std::array<uint32, 6> order = { actionSilence, actionData, actionFin, actionReset, actionWindow, actionAddress };
		std::array<uint32, 6> allowed{};
		uint32 count = 0U;
		for (uint32 action : order) {
			if ((policy.actions & action) != 0U) {
				allowed[count] = action;
				count++;
			}
		}

		if (count == 0U) {
			return;
		}

		uint32 action = allowed[chance.Below(count)];
		if (action == actionData) {
			SendPeerData();
		} else if (action == actionFin) {
			peer.Reply(tcpFin | tcpAck, {});
		} else if (action == actionReset) {
			peer.Reply(tcpRst | tcpAck, {});
		} else if (action == actionWindow) {
			peer.SetWindow(chance.Percent(50U) ? 0U : 65535U);
		} else if (action == actionAddress) {
			MoveAddress();
		}
	}


	// One chunk of the peer's stream. The stack is polled after it, so the link never holds more than one of these frames.
	void SendPeerData() {
		if (!dataAllowed || peerSent >= peerDataLimit) {
			return;
		}

		std::array<uint8, 100> chunk{};
		uint32 size = 1U + chance.Below(100U);
		if (size > peerDataLimit - peerSent) {
			size = peerDataLimit - peerSent;
		}

		for (uint32 index = 0U; index < size; index++) {
			chunk[index] = PeerByte(peerSent + index);
		}

		peer.Reply(tcpAck, std::span<const uint8>(chunk.data(), size));
		peerSent = peerSent + size;
		stack.Poll();
	}
};


// The peer's answer to the DNS query of the client: the question is copied, and the answer is addressB.
void AnswerDnsQuery(ScriptedPeerLink& peer, uint16 sourcePort, uint16 destinationPort, std::span<const uint8> query) {
	if (destinationPort != 53U || query.size() < 12U || query.size() > 128U) {
		return;
	}

	std::array<uint8, 160> response{};
	response[0] = query[0];
	response[1] = query[1];
	response[2] = 0x81U;
	response[3] = 0x80U;
	response[5] = 1U;
	response[7] = 1U;
	std::size_t length = 12U;
	for (std::size_t index = 12U; index < query.size(); index++) {
		response[length] = query[index];
		length++;
	}

	const std::array<uint8, 16> answer = {
		0xC0U, 0x0CU, 0x00U, 0x01U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 0x3CU, 0x00U, 0x04U,
		addressB.bytes[0], addressB.bytes[1], addressB.bytes[2], addressB.bytes[3]
	};
	for (std::size_t index = 0U; index < answer.size(); index++) {
		response[length] = answer[index];
		length++;
	}

	peer.ReplyDatagram(53U, sourcePort, std::span<const uint8>(response.data(), length));
}


SocketAdapter::Parameters ParametersWithTimeout() {
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = connectTimeoutMs;
	return parameters;
}


bool NeverReady(FuzzStack& stack) {
	static_cast<void>(stack);
	return false;
}


bool OpenStatusAllowed(ResultStatus status) {
	return status == ResultStatus::ok || status == ResultStatus::timeout || status == ResultStatus::noConnection || status == ResultStatus::busy || status == ResultStatus::notFound;
}


// Every call ends at its limit, plus one step of the runner.
void CheckEndedWithin(uint32 begin, uint32 limitMs) {
	VHAL_CHECK(simulatedNowMs - begin <= limitMs + maxStepMs);
}


// The stack, the peer and the port of a run, with the runner between them. The port is declared last, so it goes first.
struct Rig {
	ScriptedPeerLink link{ macA };
	FuzzStack stack{ link };
	ChaosRunner runner;
	SocketPort<ChaosRunner> port{ runner };


	Rig(uint32 seed, Policy policy) : runner(stack, link, seed, policy) {
		VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		link.SetTcpRule(&AcknowledgeAll);
		VHAL_CHECK_EQ(port.SetParameters(ParametersWithTimeout()), ResultStatus::ok);
		port.SetIoTimeout(ioTimeoutMs);
	}
};


ResultStatus OpenToPeer(SocketPort<ChaosRunner>& port) {
	return port.Open("192.168.1.1", ScriptedPeerLink::servicePort);
}


// Opens again after the network has calmed, and closes and waits between the tries. A connection that stays busy for ever fails here.
void OpenUntilOk(SocketPort<ChaosRunner>& port, ChaosRunner& runner) {
	for (uint32 attempt = 0U; attempt < 600U; attempt++) {
		ResultStatus status = OpenToPeer(port);
		if (status == ResultStatus::ok) {
			return;
		}

		VHAL_CHECK(status == ResultStatus::busy || status == ResultStatus::timeout || status == ResultStatus::noConnection);
		static_cast<void>(port.Close());
		static_cast<void>(runner.Wait(1000U, NeverReady));
	}

	VHAL_CHECK(false);
}


// One write and one read on an open connection. Each call ends at its limit, and its status is one of the ones the port may give.
void ExerciseOpenConnection(Rig& rig) {
	std::array<uint8, writeSize> out{};
	for (uint32 index = 0U; index < writeSize; index++) {
		out[index] = ClientByte(index);
	}

	uint32 begin = simulatedNowMs;
	ResultStatus written = rig.port.WriteByteArray(out.data(), writeSize);
	CheckEndedWithin(begin, ioTimeoutMs);
	VHAL_CHECK(written == ResultStatus::ok || written == ResultStatus::timeout || written == ResultStatus::writeError);

	std::array<uint8, 64> in{};
	begin = simulatedNowMs;
	Result<uint32> received = rig.port.ReadByteArray(in.data(), static_cast<uint32>(in.size()));
	CheckEndedWithin(begin, ioTimeoutMs);
	if (received.IsOk()) {
		VHAL_CHECK(received.Value() >= 1U && received.Value() <= in.size());
	} else {
		VHAL_CHECK(received.Error() == ResultStatus::timeout || received.Error() == ResultStatus::connectionClosed || received.Error() == ResultStatus::readError);
	}
}


// Open, read, write, close, three times, then the network calms and a new open must succeed.
void RunPolicy(Policy policy, uint32 seed) {
	ResetPeerState();
	Rig rig(seed, policy);
	for (uint32 round = 0U; round < dataRunRounds; round++) {
		uint32 begin = simulatedNowMs;
		ResultStatus opened = OpenToPeer(rig.port);
		CheckEndedWithin(begin, connectTimeoutMs);
		VHAL_CHECK(OpenStatusAllowed(opened));
		if (opened == ResultStatus::ok) {
			rig.runner.SetDataAllowed(true);
			ExerciseOpenConnection(rig);
			rig.runner.SetDataAllowed(false);
		}

		static_cast<void>(rig.port.Close());
	}

	rig.runner.Calm();
	OpenUntilOk(rig.port, rig.runner);
	static_cast<void>(rig.port.Close());
}


// Each runner of the list ends every call at its timeout and opens again after the storm.
static void EveryRunnerPolicyEndsEveryCallAndReconnects() {
	const std::array<Policy, 5> policies = {
		Policy{ 100U, 0U, 0U },
		Policy{ 40U, 0U, 0U },
		Policy{ 0U, 0U, 0U },
		Policy{ 50U, 40U, everyAction },
		Policy{ 50U, 50U, actionAddress | actionReset | actionSilence },
	};
	for (const Policy& policy : policies) {
		for (uint32 seed = 1U; seed <= 12U; seed++) {
			RunPolicy(policy, seed);
		}
	}
}


// Only benign events happen: the peer sends its stream in pieces, the window moves, and it stays silent. Every byte the client reads is the peer's
// byte at its position, and every byte the client writes reaches the peer in order.
static void BenignEventsNeverMixOrLoseBytes() {
	const Policy benign{ 50U, 30U, benignActions };
	for (uint32 seed = 1U; seed <= 12U; seed++) {
		ResetPeerState();
		Rig rig(seed, benign);
		rig.port.SetIoTimeout(2000U);
		VHAL_CHECK_EQ(OpenToPeer(rig.port), ResultStatus::ok);
		rig.runner.SetDataAllowed(true);

		std::array<uint8, writeSize> out{};
		for (uint32 index = 0U; index < writeSize; index++) {
			out[index] = ClientByte(index);
		}
		VHAL_CHECK_EQ(rig.port.WriteByteArray(out.data(), writeSize), ResultStatus::ok);

		std::array<uint8, peerDataLimit> received{};
		uint32 total = 0U;
		while (total < peerDataLimit) {
			Result<uint32> got = rig.port.ReadByteArray(received.data() + total, peerDataLimit - total);
			VHAL_CHECK(got.IsOk());
			if (got.IsErr()) {
				break;
			}

			total = total + got.Value();
		}

		bool streamMatches = total == peerDataLimit;
		for (uint32 index = 0U; index < total && streamMatches; index++) {
			streamMatches = received[index] == PeerByte(index);
		}
		VHAL_CHECK(streamMatches);

		static_cast<void>(rig.runner.Wait(500U, NeverReady));
		VHAL_CHECK_EQ(capturedLength, writeSize);
		bool written = true;
		for (uint32 index = 0U; index < capturedLength && written; index++) {
			written = captured[index] == ClientByte(index);
		}
		VHAL_CHECK(written);

		rig.runner.SetDataAllowed(false);
		VHAL_CHECK_EQ(rig.port.Close(), ResultStatus::ok);
	}
}


// One event between two calls of an open connection, applied while no call runs: the next read and write must say what happened, and the port
// closes and opens again once the network calms.
enum class PeerEvent {
	Fin,
	Reset,
	Data,
	Silence,
	AddressChange,
	Count
};


static void EachPeerEventBetweenTwoCallsIsSeen() {
	const std::array<PeerEvent, 5> events = { PeerEvent::Fin, PeerEvent::Reset, PeerEvent::Data, PeerEvent::Silence, PeerEvent::AddressChange };
	for (PeerEvent event : events) {
		ResetPeerState();
		Rig rig(1U, Policy{});
		VHAL_CHECK_EQ(OpenToPeer(rig.port), ResultStatus::ok);

		std::array<uint8, 10> chunk{};
		for (uint32 index = 0U; index < chunk.size(); index++) {
			chunk[index] = PeerByte(index);
		}
		if (event == PeerEvent::Fin) {
			rig.link.Reply(tcpFin | tcpAck, {});
		} else if (event == PeerEvent::Reset) {
			rig.link.Reply(tcpRst | tcpAck, {});
		} else if (event == PeerEvent::Data) {
			rig.link.Reply(tcpAck, std::span<const uint8>(chunk.data(), chunk.size()));
		} else if (event == PeerEvent::AddressChange) {
			rig.runner.MoveAddress();
		}

		std::array<uint8, 64> in{};
		uint32 begin = simulatedNowMs;
		Result<uint32> received = rig.port.ReadByteArray(in.data(), static_cast<uint32>(in.size()));
		CheckEndedWithin(begin, ioTimeoutMs);
		if (event == PeerEvent::Data) {
			VHAL_CHECK(received.IsOk());
			VHAL_CHECK_EQ(received.Value(), static_cast<uint32>(chunk.size()));
			bool matches = true;
			for (uint32 index = 0U; index < chunk.size() && matches; index++) {
				matches = in[index] == chunk[index];
			}
			VHAL_CHECK(matches);
		} else if (event == PeerEvent::Fin) {
			VHAL_CHECK(received.IsErr() && received.Error() == ResultStatus::connectionClosed);
		} else if (event == PeerEvent::Silence) {
			VHAL_CHECK(received.IsErr() && received.Error() == ResultStatus::timeout);
		} else {
			VHAL_CHECK(received.IsErr() && received.Error() == ResultStatus::readError);
		}

		std::array<uint8, writeSize> out{};
		begin = simulatedNowMs;
		ResultStatus written = rig.port.WriteByteArray(out.data(), writeSize);
		CheckEndedWithin(begin, ioTimeoutMs);
		if (event == PeerEvent::Reset || event == PeerEvent::AddressChange) {
			VHAL_CHECK_EQ(written, ResultStatus::writeError);
		} else {
			VHAL_CHECK_EQ(written, ResultStatus::ok);
		}

		static_cast<void>(rig.port.Close());
		rig.runner.Calm();
		OpenUntilOk(rig.port, rig.runner);
		static_cast<void>(rig.port.Close());
	}
}


// The states of a connection that a port can leave behind, each reached between two calls.
enum class PortState {
	Fresh,
	Established,
	UnsentRing,
	UnreadData,
	PeerFin,
	PeerReset,
	AddressMoved,
	Closed,
	FailedOpen,
	Count
};


// Brings the port to state. The steps are the peer's and the network's, and the port is only opened and closed by the test.
void ReachState(SocketPort<ChaosRunner>& port, ChaosRunner& runner, ScriptedPeerLink& link, PortState state) {
	if (state == PortState::Fresh) {
		return;
	}

	if (state == PortState::FailedOpen) {
		link.SetTcpRule(nullptr);
		VHAL_CHECK_EQ(OpenToPeer(port), ResultStatus::timeout);
		link.SetTcpRule(&AcknowledgeAll);
		return;
	}

	VHAL_CHECK_EQ(OpenToPeer(port), ResultStatus::ok);
	std::array<uint8, 50> chunk{};
	for (uint32 index = 0U; index < chunk.size(); index++) {
		chunk[index] = PeerByte(index);
	}

	if (state == PortState::UnsentRing) {
		link.SetWindow(0U);
		link.Reply(tcpAck, {});
		static_cast<void>(runner.Wait(0U, NeverReady));
		std::array<uint8, writeSize> out{};
		VHAL_CHECK_EQ(port.WriteByteArray(out.data(), writeSize), ResultStatus::ok);
	} else if (state == PortState::UnreadData) {
		link.Reply(tcpAck, std::span<const uint8>(chunk.data(), chunk.size()));
		static_cast<void>(runner.Wait(0U, NeverReady));
	} else if (state == PortState::PeerFin) {
		link.Reply(tcpFin | tcpAck, {});
		static_cast<void>(runner.Wait(0U, NeverReady));
	} else if (state == PortState::PeerReset) {
		link.Reply(tcpRst | tcpAck, {});
		static_cast<void>(runner.Wait(0U, NeverReady));
	} else if (state == PortState::AddressMoved) {
		runner.MoveAddress();
		static_cast<void>(runner.Wait(0U, NeverReady));
	} else if (state == PortState::Closed) {
		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
	}
}


// A port in each state is destroyed. Its connection then goes on in the stack, and the stack must give its slot back: with one connection, a new
// port on the same stack opens once the network calms, and that is the check.
static void DestroyingThePortInEachStateFreesTheSlot() {
	for (uint32 index = 0U; index < static_cast<uint32>(PortState::Count); index++) {
		ResetPeerState();
		PortState state = static_cast<PortState>(index);
		ScriptedPeerLink link{ macA };
		FuzzStack stack{ link };
		VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
		link.SetTcpRule(&AcknowledgeAll);
		ChaosRunner runner(stack, link, 1U, Policy{});
		{
			SocketPort<ChaosRunner> port{ runner };
			VHAL_CHECK_EQ(port.SetParameters(ParametersWithTimeout()), ResultStatus::ok);
			ReachState(port, runner, link, state);
		}

		runner.Calm();
		SocketPort<ChaosRunner> next{ runner };
		VHAL_CHECK_EQ(next.SetParameters(ParametersWithTimeout()), ResultStatus::ok);
		OpenUntilOk(next, runner);
		static_cast<void>(next.Close());
	}
}


// The runner ends the port's wait at its first step, so the resolution is cut short and cancelled, and the port is destroyed after it. The resolver
// is then free: a new port with the same resolver resolves the name, and the answer to the cut-off query is not taken for the new one.
static void DestroyedPortLeavesItsResolverFree() {
	ResetPeerState();
	ScriptedPeerLink link{ macA };
	FuzzStack stack{ link };
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	link.SetTcpRule(&AcknowledgeAll);
	link.SetUdpRule(&AnswerDnsQuery);
	TcpIp::DnsClient<FuzzStack> resolver{ stack, &TcpTestRandom };
	resolver.SetServers(addressB, std::nullopt);
	ChaosRunner runner(stack, link, 1U, Policy{});
	{
		SocketPort<ChaosRunner, TcpIp::DnsClient<FuzzStack>> first{ runner, resolver };
		VHAL_CHECK_EQ(first.SetParameters(ParametersWithTimeout()), ResultStatus::ok);
		runner.StopNextWait();
		uint32 begin = simulatedNowMs;
		ResultStatus status = first.Open("peer.example", ScriptedPeerLink::servicePort);
		CheckEndedWithin(begin, 0U);
		VHAL_CHECK_EQ(status, ResultStatus::timeout);
	}

	SocketPort<ChaosRunner, TcpIp::DnsClient<FuzzStack>> second{ runner, resolver };
	VHAL_CHECK_EQ(second.SetParameters(ParametersWithTimeout()), ResultStatus::ok);
	VHAL_CHECK_EQ(second.Open("peer.example", ScriptedPeerLink::servicePort), ResultStatus::ok);
	static_cast<void>(second.Close());
}


// A resolver whose answers never come: Resolve ends at the connect timeout, and the next name starts at once.
static void SilentResolverEndsAtItsTimeout() {
	ResetPeerState();
	ScriptedPeerLink link{ macA };
	FuzzStack stack{ link };
	VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	TcpIp::DnsClient<FuzzStack> resolver{ stack, &TcpTestRandom };
	resolver.SetServers(addressB, std::nullopt);
	ChaosRunner runner(stack, link, 1U, Policy{ 50U, 0U, 0U });
	SocketPort<ChaosRunner, TcpIp::DnsClient<FuzzStack>> port{ runner, resolver };
	VHAL_CHECK_EQ(port.SetParameters(ParametersWithTimeout()), ResultStatus::ok);

	uint32 begin = simulatedNowMs;
	Result<Ipv4Address> resolved = port.Resolve("silent.example");
	CheckEndedWithin(begin, connectTimeoutMs);
	VHAL_CHECK(resolved.IsErr());
	VHAL_CHECK_EQ(resolved.Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(port.Resolve("silent.example").Error(), ResultStatus::timeout);
}


}


int main() {
	EveryRunnerPolicyEndsEveryCallAndReconnects();
	BenignEventsNeverMixOrLoseBytes();
	EachPeerEventBetweenTwoCallsIsSeen();
	DestroyingThePortInEachStateFreesTheSlot();
	DestroyedPortLeavesItsResolverFree();
	SilentResolverEndsAtItsTimeout();
	return VhalCheck::Finish("TestSocketPortRunners");
}
