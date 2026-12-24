#include "HoldCheckRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The hand-over of a pooled connection, on one thread, with the lock of HoldCheckRunner. The server's runner steps the client and the client's
// runner steps the server, and a step of a test is the other thread: it closes a connection or accepts the next one in the middle of a wait of
// the first side. Each function of the lock is checked by the runner, so a call that nests fails the test. The results are the ones the contract
// gives: a read or a write whose connection was closed under it ends, and the next connection of the slot is not taken by the old call.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildHandOverServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildHandOverClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildHandOverServerStack>;
using ClientStack = TcpIp::Interface<&BuildHandOverClientStack>;
using ServerRunner = HoldCheckRunner<ServerStack, false>;
using ClientRunner = HoldCheckRunner<ClientStack, false>;
using Listener = SocketListenerPort<ServerRunner, 1U>;
using ClientPort = SocketPort<ClientRunner>;


inline constexpr uint16 listenPort = 8080U;
inline constexpr uint32 holdMs = 5U;


// One step of the other side: the clock moves by a millisecond, and the stack is polled.
void StepServer(ServerStack& server) {
	simulatedNowMs = simulatedNowMs + 1U;
	server.Poll();
}


void StepClient(ClientStack& client) {
	simulatedNowMs = simulatedNowMs + 1U;
	client.Poll();
}


SocketListenerAdapter::Parameters ListenParameters() {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = listenPort;
	parameters.backlog = 2U;
	return parameters;
}


ResultStatus ConnectClient(ClientPort& port) {
	ResultStatus set = port.SetParameters(SocketAdapter::Parameters());
	if (set != ResultStatus::ok) {
		return set;
	}

	port.SetIoTimeout(2000U);
	return port.Open("192.168.1.10", listenPort);
}


// Two stacks on one wire, and their runners: each runner's step is the other stack, so a wait of one side moves the other side too.
// The steps are declared before the runners, and the test's own steps are added by the caller through the hooks it passes.
struct HandOverPair {
	SimulatedLink serverLink{ macA };
	SimulatedLink clientLink{ macB };
	ServerStack server{ serverLink };
	ClientStack client{ clientLink };
};


}


// A pooled connection is closed by its user, and the listener takes the next connection into the same slot. The second accept returns the same
// port object, and the connection reads its own data.
static void ClosedSlotTakesTheNextConnection() {
	simulatedNowMs = 1000U;
	HandOverPair pair;
	VHAL_CHECK_EQ(pair.server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	SimulatedLink::Connect(pair.serverLink, pair.clientLink);

	auto clientStep = [&pair]() {
		StepClient(pair.client);
	};
	ServerRunner serverRunner(pair.server, clientStep);
	auto serverStep = [&pair]() {
		StepServer(pair.server);
	};
	ClientRunner clientRunner(pair.client, serverStep);
	Listener listener(serverRunner);
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	listener.SetAcceptTimeout(2000U);

	ClientPort first(clientRunner);
	VHAL_CHECK_EQ(ConnectClient(first), ResultStatus::ok);
	Result<SocketAdapter *> one = listener.Accept();
	VHAL_CHECK(one.IsOk());
	SocketAdapter *slot = one.Value();
	VHAL_CHECK_EQ(first.WriteString("one"), ResultStatus::ok);
	std::array<uint8, 3> firstBytes{};
	Result<uint32> firstRead = slot->ReadByteArray(firstBytes.data(), 3U);
	VHAL_CHECK(firstRead.IsOk());
	VHAL_CHECK_EQ(firstRead.Value(), 3U);
	VHAL_CHECK_EQ(firstBytes[0], static_cast<uint8>('o'));
	VHAL_CHECK_EQ(firstBytes[2], static_cast<uint8>('e'));

	VHAL_CHECK_EQ(slot->Close(), ResultStatus::ok);
	VHAL_CHECK(!slot->IsOpen());

	ClientPort second(clientRunner);
	VHAL_CHECK_EQ(ConnectClient(second), ResultStatus::ok);
	Result<SocketAdapter *> two = listener.Accept();
	VHAL_CHECK(two.IsOk());
	VHAL_CHECK(two.Value() == slot);
	VHAL_CHECK(slot->IsOpen());
	VHAL_CHECK_EQ(second.WriteString("two"), ResultStatus::ok);
	std::array<uint8, 3> secondBytes{};
	Result<uint32> secondRead = slot->ReadByteArray(secondBytes.data(), 3U);
	VHAL_CHECK(secondRead.IsOk());
	VHAL_CHECK_EQ(secondBytes[0], static_cast<uint8>('t'));
	VHAL_CHECK_EQ(secondBytes[2], static_cast<uint8>('o'));
}


// A read of a pooled connection waits. Meanwhile the other thread closes the connection and the listener adopts the waiting connection of the
// backlog into the same slot, which already holds its bytes. The read ends with connectionClosed, since the stack refuses the old handle, and it
// takes none of the new connection's bytes: the
// buffer keeps its zeros, and the next read of the slot gets the bytes of the new connection.
static void CloseAndAdoptDuringAWaitingReadNeverReadsTheNewConnection() {
	simulatedNowMs = 1000U;
	HandOverPair pair;
	VHAL_CHECK_EQ(pair.server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	SimulatedLink::Connect(pair.serverLink, pair.clientLink);

	SocketAdapter *slot = nullptr;
	Listener *listenerPointer = nullptr;
	Result<SocketAdapter *> adopted = ResultStatus::notReady;
	uint32 armedAt = 0U;
	bool armed = false;
	bool fired = false;
	auto serverHook = [&]() {
		StepClient(pair.client);
		if (armed && !fired && simulatedNowMs >= armedAt + holdMs) {
			fired = true;
			static_cast<void>(slot->Close());
			adopted = listenerPointer->Accept();
		}
	};
	ServerRunner serverRunner(pair.server, serverHook);
	auto serverStep = [&pair]() {
		StepServer(pair.server);
	};
	ClientRunner clientRunner(pair.client, serverStep);
	Listener listener(serverRunner);
	listenerPointer = &listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	listener.SetAcceptTimeout(2000U);

	ClientPort first(clientRunner);
	ClientPort second(clientRunner);
	VHAL_CHECK_EQ(ConnectClient(first), ResultStatus::ok);
	VHAL_CHECK_EQ(ConnectClient(second), ResultStatus::ok);
	Result<SocketAdapter *> one = listener.Accept();
	VHAL_CHECK(one.IsOk());
	slot = one.Value();
	VHAL_CHECK_EQ(second.WriteString("NEW"), ResultStatus::ok);
	for (uint32 round = 0U; round < 50U; round++) {
		static_cast<void>(serverRunner.Wait(0U, [](ServerStack&) -> bool {
			return true;
		}));
	}

	armedAt = simulatedNowMs;
	armed = true;
	std::array<uint8, 3> buffer{};
	Result<uint32> read = slot->ReadByteArray(buffer.data(), 3U);
	VHAL_CHECK(fired);
	VHAL_CHECK(read.IsErr());
	VHAL_CHECK_EQ(read.Error(), ResultStatus::connectionClosed);
	VHAL_CHECK_EQ(buffer[0], static_cast<uint8>(0U));
	VHAL_CHECK(adopted.IsOk());
	VHAL_CHECK(adopted.Value() == slot);
	VHAL_CHECK(slot->IsOpen());

	std::array<uint8, 3> newBytes{};
	Result<uint32> newRead = slot->ReadByteArray(newBytes.data(), 3U);
	VHAL_CHECK(newRead.IsOk());
	VHAL_CHECK_EQ(newBytes[0], static_cast<uint8>('N'));
	VHAL_CHECK_EQ(newBytes[2], static_cast<uint8>('W'));
}


// A write that waits for room in the send ring ends with writeError when the other thread closes its connection, and the write does not send
// anything through a connection that is no longer its own.
static void CloseDuringAWaitingWriteEndsTheWrite() {
	simulatedNowMs = 1000U;
	HandOverPair pair;
	VHAL_CHECK_EQ(pair.server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(pair.client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);
	SimulatedLink::Connect(pair.serverLink, pair.clientLink);

	ClientPort *clientPort = nullptr;
	uint32 armedAt = 0U;
	bool armed = false;
	bool fired = false;
	auto clientHook = [&]() {
		StepServer(pair.server);
		if (armed && !fired && simulatedNowMs >= armedAt + holdMs) {
			fired = true;
			static_cast<void>(clientPort->Close());
		}
	};
	ClientRunner clientRunner(pair.client, clientHook);
	auto clientStep = [&pair]() {
		StepClient(pair.client);
	};
	ServerRunner serverRunner(pair.server, clientStep);
	Listener listener(serverRunner);
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	listener.SetAcceptTimeout(2000U);

	ClientPort client(clientRunner);
	clientPort = &client;
	VHAL_CHECK_EQ(ConnectClient(client), ResultStatus::ok);
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());

	std::array<uint8, 65536U> bulk{};
	for (std::size_t index = 0U; index < bulk.size(); index++) {
		bulk[index] = static_cast<uint8>(index);
	}

	armedAt = simulatedNowMs;
	armed = true;
	ResultStatus written = client.WriteByteArray(bulk.data(), static_cast<uint32>(bulk.size()));
	VHAL_CHECK(fired);
	VHAL_CHECK_EQ(written, ResultStatus::writeError);
	VHAL_CHECK(!client.IsOpen());
}


int main() {
	ClosedSlotTakesTheNextConnection();
	CloseAndAdoptDuringAWaitingReadNeverReadsTheNewConnection();
	CloseDuringAWaitingWriteEndsTheWrite();
	return VhalCheck::Finish("TestSocketPortHandOver");
}
