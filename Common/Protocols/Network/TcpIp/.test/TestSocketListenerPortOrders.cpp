#include "PairRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The listener port over two of our stacks on one simulated wire, in the orders of its calls and with its pool sizes of 1, 2 and 3. A pooled
// connection that is closed and handed out again must not carry its bytes, its I/O timeout, its peer or its parameters into the next connection,
// and the connections that a listener holds when it is closed or destroyed must end on the wire. The server listens, and the client connects.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(4U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using ClientPort = SocketPort<ClientRunner>;
using Listener1 = SocketListenerPort<ServerRunner, 1>;
using Listener2 = SocketListenerPort<ServerRunner, 2>;
using Listener3 = SocketListenerPort<ServerRunner, 3>;

constexpr uint16 firstPort = 7000U;
constexpr uint16 secondPort = 7100U;
constexpr uint32 pairStepMs = 1U;
constexpr uint32 longWaitMs = 2000U;
constexpr uint32 oldDataSize = 1000U;


void ServerStep(ServerStack& server) {
	simulatedNowMs = simulatedNowMs + pairStepMs;
	server.Poll();
}


void ClientStep(ClientStack& client) {
	simulatedNowMs = simulatedNowMs + pairStepMs;
	client.Poll();
}


// Builds the two stacks with their runners, each of which polls the other side, and runs body with them.
template <typename Body>
void WithPair(Body body) {
	simulatedNowMs = 1000U;
	SimulatedLink serverLink(macA);
	SimulatedLink clientLink(macB);
	SimulatedLink::Connect(serverLink, clientLink);
	ServerStack server(serverLink);
	ClientStack client(clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	auto clientStep = [&client]() {
		ClientStep(client);
	};
	ServerRunner serverRunner(server, clientStep);
	auto serverStep = [&server]() {
		ServerStep(server);
	};
	ClientRunner clientRunner(client, serverStep);
	body(server, client, serverRunner, clientRunner);
}


SocketListenerAdapter::Parameters ListenParameters(uint16 port, uint8 backlog) {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = port;
	parameters.backlog = backlog;
	return parameters;
}


// A client port that connects to the server's address on port, and waits for the handshake through the pair.
ResultStatus ConnectClient(ClientPort& port, uint16 listenPort) {
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	port.SetIoTimeout(longWaitMs);
	return port.Open("192.168.1.10", listenPort);
}


// The bytes of the connection that is closed: each is a function of its position, so an old byte that shows in a new connection is seen.
uint8 OldByte(uint32 index) {
	return static_cast<uint8>((index * 3U) & 0xFFU);
}


// Runs one call of the three of an order and returns the port the listener is bound to after it, or 0 when it is closed.
uint16 RunListenerCall(Listener2& listener, uint32 call, uint16 listening) {
	if (call == 0U) {
		Result<SocketAdapter *> accepted = listener.Accept();
		VHAL_CHECK(accepted.IsErr());
		VHAL_CHECK_EQ(accepted.Error(), listening == 0U ? ResultStatus::noConnection : ResultStatus::timeout);
		return listening;
	}

	if (call == 1U) {
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
		return 0U;
	}

	// Open binds the first port with backlog 2, and SetParameters binds the second with backlog 1: a listener has one way to bind, so both are calls of it.
	uint16 port = (call == 2U) ? firstPort : secondPort;
	uint8 backlog = (call == 2U) ? 2U : 1U;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(port, backlog)), ResultStatus::ok);
	Result<uint16> local = listener.GetLocalPort();
	VHAL_CHECK(local.IsOk());
	VHAL_CHECK_EQ(local.Value(), port);
	return port;
}


// Every order of three calls, with repeats, is run on a new pair: 64 orders in all. After each order the listener is either closed, and a client's
// connect is refused, or bound, and a client connects and is accepted with the client's address as the peer.
static void EveryOrderOfThreeListenerCallsLeavesAWorkingListener() {
	for (uint32 order = 0U; order < 64U; order++) {
		WithPair([order](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
			static_cast<void>(server);
			static_cast<void>(client);
			Listener2 listener{ serverRunner };
			listener.SetAcceptTimeout(0U);
			uint16 listening = 0U;
			for (uint32 step = 0U; step < 3U; step++) {
				listening = RunListenerCall(listener, (order >> (2U * step)) & 3U, listening);
			}

			ClientPort probe{ clientRunner };
			if (listening == 0U) {
				ResultStatus refused = ConnectClient(probe, firstPort);
				VHAL_CHECK(refused != ResultStatus::ok);
				return;
			}

			VHAL_CHECK_EQ(ConnectClient(probe, listening), ResultStatus::ok);
			listener.SetAcceptTimeout(longWaitMs);
			Result<SocketAdapter *> accepted = listener.Accept();
			VHAL_CHECK(accepted.IsOk());
			Result<Endpoint> peer = accepted.Value()->GetPeer();
			VHAL_CHECK(peer.IsOk());
			VHAL_CHECK(peer.Value().address == addressB);
			VHAL_CHECK_EQ(accepted.Value()->Close(), ResultStatus::ok);
			VHAL_CHECK_EQ(probe.Close(), ResultStatus::ok);
		});
	}
}


// With a pool of one, a second connection waits in the stack while the one slot is taken: Accept says busy, and the bytes of the waiting peer are
// kept. When the slot is closed, the same slot takes the waiting connection, and its bytes arrive in order.
static void PoolOfOneIsBusyUntilItsConnectionCloses() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener1 listener{ serverRunner };
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);

		ClientPort first{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		Result<SocketAdapter *> one = listener.Accept();
		VHAL_CHECK(one.IsOk());
		SocketAdapter *connection = one.Value();

		ClientPort second{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(second, firstPort), ResultStatus::ok);
		const std::array<uint8, 6> word = { 's', 'e', 'c', 'o', 'n', 'd' };
		VHAL_CHECK_EQ(second.WriteByteArray(word.data(), static_cast<uint32>(word.size())), ResultStatus::ok);

		listener.SetAcceptTimeout(0U);
		Result<SocketAdapter *> busy = listener.Accept();
		VHAL_CHECK(busy.IsErr());
		VHAL_CHECK_EQ(busy.Error(), ResultStatus::busy);

		VHAL_CHECK_EQ(connection->Close(), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);
		Result<SocketAdapter *> reused = listener.Accept();
		VHAL_CHECK(reused.IsOk());
		VHAL_CHECK(reused.Value() == connection);
		std::array<uint8, 6> received{};
		VHAL_CHECK_EQ(reused.Value()->ReadExact(received.data(), static_cast<uint32>(received.size())), ResultStatus::ok);
		VHAL_CHECK(received == word);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
	});
}


// With a pool of three and four waiting connections, the fourth is taken only when a slot is closed, and it takes the slot of the first one.
static void PoolOfThreeHandsTheWaitingConnectionToAFreedSlot() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener3 listener{ serverRunner };
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 4U)), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);

		std::array<ClientPort, 4> clients{ ClientPort{ clientRunner }, ClientPort{ clientRunner }, ClientPort{ clientRunner }, ClientPort{ clientRunner } };
		std::array<SocketAdapter *, 3> accepted{};
		for (std::size_t index = 0U; index < clients.size(); index++) {
			VHAL_CHECK_EQ(ConnectClient(clients[index], firstPort), ResultStatus::ok);
		}

		for (std::size_t index = 0U; index < accepted.size(); index++) {
			Result<SocketAdapter *> taken = listener.Accept();
			VHAL_CHECK(taken.IsOk());
			accepted[index] = taken.Value();
		}

		listener.SetAcceptTimeout(0U);
		Result<SocketAdapter *> full = listener.Accept();
		VHAL_CHECK(full.IsErr());
		VHAL_CHECK_EQ(full.Error(), ResultStatus::busy);

		const std::array<uint8, 6> word = { 'f', 'o', 'u', 'r', 't', 'h' };
		VHAL_CHECK_EQ(clients[3].WriteByteArray(word.data(), static_cast<uint32>(word.size())), ResultStatus::ok);
		VHAL_CHECK_EQ(accepted[0]->Close(), ResultStatus::ok);

		listener.SetAcceptTimeout(longWaitMs);
		Result<SocketAdapter *> reused = listener.Accept();
		VHAL_CHECK(reused.IsOk());
		VHAL_CHECK(reused.Value() == accepted[0]);
		std::array<uint8, 6> received{};
		VHAL_CHECK_EQ(reused.Value()->ReadExact(received.data(), static_cast<uint32>(received.size())), ResultStatus::ok);
		VHAL_CHECK(received == word);
		for (ClientPort& port : clients) {
			VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		}
	});
}


// A pooled connection is closed while its last data and its FIN still go out, and a new client takes the slot. The old client reads the old bytes
// and then the end of the stream; the new one reads only its own bytes. The new connection starts with the default I/O timeout, and its peer is the
// new client, not the old one.
static void ReusedSlotKeepsTheOldBytesOnTheOldConnection() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener1 listener{ serverRunner };
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);

		ClientPort old{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(old, firstPort), ResultStatus::ok);
		Result<SocketAdapter *> first = listener.Accept();
		VHAL_CHECK(first.IsOk());
		SocketAdapter *connection = first.Value();
		Result<Endpoint> oldPeer = connection->GetPeer();
		VHAL_CHECK(oldPeer.IsOk());
		connection->SetIoTimeout(1234U);

		std::array<uint8, oldDataSize> oldBytes{};
		for (uint32 index = 0U; index < oldDataSize; index++) {
			oldBytes[index] = OldByte(index);
		}
		VHAL_CHECK_EQ(connection->WriteByteArray(oldBytes.data(), oldDataSize), ResultStatus::ok);
		VHAL_CHECK_EQ(connection->Close(), ResultStatus::ok);

		ClientPort fresh{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(fresh, firstPort), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);
		Result<SocketAdapter *> second = listener.Accept();
		VHAL_CHECK(second.IsOk());
		VHAL_CHECK(second.Value() == connection);
		VHAL_CHECK_EQ(second.Value()->GetIoTimeout(), SocketAdapter::DefaultIoTimeoutMs);
		Result<Endpoint> freshPeer = second.Value()->GetPeer();
		VHAL_CHECK(freshPeer.IsOk());
		VHAL_CHECK(freshPeer.Value().address == addressB);
		VHAL_CHECK(freshPeer.Value().port != oldPeer.Value().port);

		const std::array<uint8, 9> word = { 'N', 'E', 'W', '-', 'B', 'Y', 'T', 'E', 'S' };
		VHAL_CHECK_EQ(fresh.WriteByteArray(word.data(), static_cast<uint32>(word.size())), ResultStatus::ok);
		std::array<uint8, 9> received{};
		VHAL_CHECK_EQ(second.Value()->ReadExact(received.data(), static_cast<uint32>(received.size())), ResultStatus::ok);
		VHAL_CHECK(received == word);

		std::array<uint8, oldDataSize> seen{};
		VHAL_CHECK_EQ(old.ReadExact(seen.data(), oldDataSize), ResultStatus::ok);
		bool matches = true;
		for (uint32 index = 0U; index < oldDataSize && matches; index++) {
			matches = seen[index] == OldByte(index);
		}
		VHAL_CHECK(matches);
		Result<uint32> end = old.ReadByteArray(seen.data(), oldDataSize);
		VHAL_CHECK(end.IsErr());
		VHAL_CHECK_EQ(end.Error(), ResultStatus::connectionClosed);

		VHAL_CHECK_EQ(second.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(old.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(fresh.Close(), ResultStatus::ok);
	});
}


// The parameters that the application sets on an accepted connection, a TLS one with a certificate and a connect timeout, do not show on the next
// connection that the same pooled port hands out. Its I/O timeout starts at the default, as the listener's contract says.
static void OldConnectionParametersDoNotShowInTheReusedPort() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener1 listener{ serverRunner };
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);

		ClientPort first{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		Result<SocketAdapter *> taken = listener.Accept();
		VHAL_CHECK(taken.IsOk());
		SocketAdapter::Parameters tls;
		tls.protocol = SocketAdapter::Protocol::Tls;
		tls.caCertificate = "old certificate";
		tls.connectTimeoutMs = 777U;
		VHAL_CHECK_EQ(taken.Value()->SetParameters(tls), ResultStatus::ok);
		VHAL_CHECK_EQ(taken.Value()->Close(), ResultStatus::ok);

		ClientPort second{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(second, firstPort), ResultStatus::ok);
		Result<SocketAdapter *> reused = listener.Accept();
		VHAL_CHECK(reused.IsOk());
		VHAL_CHECK(reused.Value() == taken.Value());
		const SocketAdapter::Parameters& parameters = reused.Value()->GetParameters();
		VHAL_CHECK(parameters.protocol == SocketAdapter::Protocol::Tcp);
		VHAL_CHECK(parameters.caCertificate == nullptr);
		VHAL_CHECK_EQ(parameters.connectTimeoutMs, SocketAdapter::Parameters().connectTimeoutMs);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
	});
}


// The listener is closed while one connection is accepted and one waits. The waiting one is reset, and the accepted one stays open and carries
// bytes both ways. Once it is closed, Accept says noConnection, and the port can bind again.
static void ClosedListenerKeepsItsAcceptedConnectionUsable() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener2 listener{ serverRunner };
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(longWaitMs);

		ClientPort accepted{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(accepted, firstPort), ResultStatus::ok);
		Result<SocketAdapter *> kept = listener.Accept();
		VHAL_CHECK(kept.IsOk());

		ClientPort waiting{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(waiting, firstPort), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);

		std::array<uint8, 4> reset{};
		Result<uint32> refused = waiting.ReadByteArray(reset.data(), static_cast<uint32>(reset.size()));
		VHAL_CHECK(refused.IsErr());
		VHAL_CHECK(refused.Error() != ResultStatus::timeout);

		const std::array<uint8, 5> outgoing = { 'a', 'l', 'i', 'v', 'e' };
		VHAL_CHECK_EQ(kept.Value()->WriteByteArray(outgoing.data(), static_cast<uint32>(outgoing.size())), ResultStatus::ok);
		std::array<uint8, 5> incoming{};
		VHAL_CHECK_EQ(accepted.ReadExact(incoming.data(), static_cast<uint32>(incoming.size())), ResultStatus::ok);
		VHAL_CHECK(incoming == outgoing);
		VHAL_CHECK_EQ(accepted.WriteByteArray(outgoing.data(), static_cast<uint32>(outgoing.size())), ResultStatus::ok);
		VHAL_CHECK_EQ(kept.Value()->ReadExact(incoming.data(), static_cast<uint32>(incoming.size())), ResultStatus::ok);
		VHAL_CHECK(incoming == outgoing);

		listener.SetAcceptTimeout(0U);
		Result<SocketAdapter *> closed = listener.Accept();
		VHAL_CHECK(closed.IsErr());
		VHAL_CHECK_EQ(closed.Error(), ResultStatus::noConnection);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		VHAL_CHECK_EQ(kept.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(accepted.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(waiting.Close(), ResultStatus::ok);
	});
}


// A listener is destroyed with one connection accepted and one waiting. The accepted client sees the end of the stream, the waiting one is reset,
// and nothing is left bound: a new listener takes the same port, and a new client connects to it.
static void DestroyedListenerEndsItsConnectionsAndFreesItsPort() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(client);
		ClientPort accepted{ clientRunner };
		ClientPort waiting{ clientRunner };
		{
			Listener2 listener{ serverRunner };
			VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
			listener.SetAcceptTimeout(longWaitMs);
			VHAL_CHECK_EQ(ConnectClient(accepted, firstPort), ResultStatus::ok);
			VHAL_CHECK(listener.Accept().IsOk());
			VHAL_CHECK_EQ(ConnectClient(waiting, firstPort), ResultStatus::ok);
		}

		std::array<uint8, 4> buffer{};
		Result<uint32> end = accepted.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(end.IsErr());
		VHAL_CHECK_EQ(end.Error(), ResultStatus::connectionClosed);
		Result<uint32> reset = waiting.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(reset.IsErr());
		VHAL_CHECK(reset.Error() != ResultStatus::timeout);

		Listener2 again{ serverRunner };
		VHAL_CHECK_EQ(again.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		again.SetAcceptTimeout(longWaitMs);
		ClientPort fresh{ clientRunner };
		VHAL_CHECK_EQ(ConnectClient(fresh, firstPort), ResultStatus::ok);
		VHAL_CHECK(again.Accept().IsOk());
		VHAL_CHECK_EQ(fresh.Close(), ResultStatus::ok);
		static_cast<void>(server);
	});
}


}


int main() {
	EveryOrderOfThreeListenerCallsLeavesAWorkingListener();
	PoolOfOneIsBusyUntilItsConnectionCloses();
	PoolOfThreeHandsTheWaitingConnectionToAFreedSlot();
	ReusedSlotKeepsTheOldBytesOnTheOldConnection();
	OldConnectionParametersDoNotShowInTheReusedPort();
	ClosedListenerKeepsItsAcceptedConnectionUsable();
	DestroyedListenerEndsItsConnectionsAndFreesItsPort();
	return VhalCheck::Finish("TestSocketListenerPortOrders");
}
