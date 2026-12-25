#include "ScriptedPeerLink.h"
#include "TickingClock.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/CooperativeRunner.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The calls of the socket port, counted through a runner that wraps the cooperative one. Each Call is one entry of the runner, and with RtosRunner
// each entry takes the lock once when nobody waits for it. Each Wait is one question that may wait. A write with room and a read with data are one
// Call, and a read that times out is one Call and one Wait: the first attempt belongs to the call that reads the port's state.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildCountStack() {
	return TcpIp::InterfaceBuilder().Clock<&TickingNowMs>().Random<&TcpTestRandom>().Tcp(1U).Udp(2U).ArpPending(2U);
}


using CountStack = TcpIp::Interface<&BuildCountStack>;


class CountingRunner {
public:
	using StackType = CountStack;
	static constexpr bool HasOwnThread = false;


private:
	CooperativeRunner<CountStack> inner;
	uint32 calls = 0U;
	uint32 waits = 0U;


public:
	explicit CountingRunner(CountStack& stack) : inner(stack) {
	}


	template <typename Function>
	auto Call(Function function) {
		calls++;
		return inner.Call(function);
	}


	template <typename Condition>
	bool Wait(uint32 timeoutMs, Condition condition) {
		waits++;
		return inner.Wait(timeoutMs, condition);
	}


	// Starts a count from zero.
	void Reset() {
		calls = 0U;
		waits = 0U;
	}


	uint32 Calls() const {
		return calls;
	}


	uint32 Waits() const {
		return waits;
	}
};


struct Rig {
	ScriptedPeerLink link{ macA };
	CountStack stack{ link };
	CountingRunner runner{ stack };
	SocketPort<CountingRunner> port{ runner };


	Rig() {
		VHAL_CHECK_EQ(stack.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	}
};


// The peer answers the SYN, and acknowledges every segment with data.
void AnswerSynAndAcknowledgeData(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen) {
	if (seen.flags == tcpSyn) {
		peer.Reply(tcpSyn | tcpAck, {});
	} else if (!seen.data.empty()) {
		peer.Reply(tcpAck, {});
	}
}


void OpenPlainConnection(Rig& rig) {
	rig.link.SetTcpRule(AnswerSynAndAcknowledgeData);
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = 5000U;
	VHAL_CHECK_EQ(rig.port.SetParameters(parameters), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.port.Open("192.168.1.1", 80U), ResultStatus::ok);
}


// A write with room for every byte is one call of the runner: the state of the port and the first send are in the same call, and no wait follows.
void WriteWithRoomIsOneCall() {
	Rig rig;
	OpenPlainConnection(rig);

	std::array<uint8, 100> data{};
	rig.runner.Reset();
	VHAL_CHECK_EQ(rig.port.WriteByteArray(data.data(), static_cast<uint32>(data.size())), ResultStatus::ok);
	VHAL_CHECK_EQ(rig.runner.Calls(), 1U);
	VHAL_CHECK_EQ(rig.runner.Waits(), 0U);
}


// A read that finds nothing times out in one call, which takes the state and the first attempt, and one wait for the rest of the I/O timeout.
void ReadThatTimesOutIsOneCallAndOneWait() {
	Rig rig;
	OpenPlainConnection(rig);
	rig.port.SetIoTimeout(300U);

	std::array<uint8, 8> buffer{};
	rig.runner.Reset();
	VHAL_CHECK_EQ(rig.port.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size())).Error(), ResultStatus::timeout);
	VHAL_CHECK_EQ(rig.runner.Calls(), 1U);
	VHAL_CHECK_EQ(rig.runner.Waits(), 1U);
}


// A read with bytes in the ring is one call, and it does not wait.
void ReadWithDataIsOneCall() {
	Rig rig;
	OpenPlainConnection(rig);

	std::array<uint8, 5> hello = { 'h', 'e', 'l', 'l', 'o' };
	rig.link.Reply(tcpAck | tcpPsh, std::span<const uint8>(hello));
	rig.stack.Poll();

	std::array<uint8, 16> buffer{};
	rig.runner.Reset();
	Result<uint32> received = rig.port.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK_EQ(received.Value(), 5U);
	VHAL_CHECK_EQ(rig.runner.Calls(), 1U);
	VHAL_CHECK_EQ(rig.runner.Waits(), 0U);
}


}


int main() {
	WriteWithRoomIsOneCall();
	ReadThatTimesOutIsOneCallAndOneWait();
	ReadWithDataIsOneCall();
	return VhalCheck::Finish("TestSocketPortCalls");
}
