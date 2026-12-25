#include "PairRunner.h"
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
#include <string_view>


// The listener port over two of our stacks on one simulated wire: the server stack listens and the client stack connects. Each test runs on
// its own pair, and each side's Wait polls the other side (PairRunner.h), so the blocking calls of one side let the other side work.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using Listener = SocketListenerPort<ServerRunner, 2>;
using ClientPort = SocketPort<ClientRunner>;


constexpr uint16 firstPort = 7000U;
constexpr uint16 secondPort = 7100U;
constexpr uint16 thirdPort = 7200U;
constexpr uint32 pairStepMs = 1U;


// The steps of the two sides advance the simulated time, so a Wait with a timeout ends with the peer's answer or without it.
void ServerStep(ServerStack& server) {
	simulatedNowMs = simulatedNowMs + pairStepMs;
	server.Poll();
}


void ClientStep(ClientStack& client) {
	simulatedNowMs = simulatedNowMs + pairStepMs;
	client.Poll();
}


// Builds the two stacks and their runners, and runs body with them. The steps are named lambdas, which outlive the runners.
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


// The parameters of a listener on port with the given backlog, and the I/O limits of the test.
SocketListenerAdapter::Parameters ListenParameters(uint16 port, uint8 backlog) {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = port;
	parameters.backlog = backlog;
	return parameters;
}


// A client port that connects to the server's address on port, and waits for the handshake through the pair.
ResultStatus ConnectClient(ClientPort& port, uint16 listenPort) {
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	port.SetIoTimeout(2000U);
	return port.Open("192.168.1.10", listenPort);
}


// The status of one Accept, ok when a connection came.
ResultStatus StatusOfAccept(Listener& listener) {
	Result<SocketAdapter *> accepted = listener.Accept();
	return accepted.IsErr() ? accepted.Error() : ResultStatus::ok;
}


// Takes the connection that is waiting in the listener, and sets its I/O limit. Null when none arrives.
SocketAdapter *AcceptWaiting(Listener& listener) {
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	if (accepted.IsErr()) {
		return nullptr;
	}

	accepted.Value()->SetIoTimeout(2000U);
	return accepted.Value();
}


// Reads exactly the bytes of text from port and checks them.
void ExpectText(SocketAdapter& port, std::string_view text) {
	std::array<uint8, 16> buffer{};
	Result<uint32> received = port.ReadByteArray(buffer.data(), static_cast<uint32>(text.size()));
	VHAL_CHECK(received.IsOk());
	if (received.IsOk()) {
		VHAL_CHECK_EQ(received.Value(), static_cast<uint32>(text.size()));
		VHAL_CHECK(std::string_view(reinterpret_cast<const char *>(buffer.data()), received.Value()) == text);
	}
}


// A slot that is used again gives a connection that starts with the default I/O timeout, not with the one of the connection before it. The
// pool has one slot, so the second accept takes the same slot.
void TestReusedSlotStartsWithDefaultIoTimeout() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(thirdPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, thirdPort), ResultStatus::ok);
		Result<SocketAdapter *> accepted = listener.Accept();
		VHAL_CHECK(accepted.IsOk());
		if (accepted.IsErr()) {
			return;
		}

		accepted.Value()->SetIoTimeout(0U);
		VHAL_CHECK_EQ(accepted.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);

		ClientPort second(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(second, thirdPort), ResultStatus::ok);
		Result<SocketAdapter *> reused = listener.Accept();
		VHAL_CHECK(reused.IsOk());
		if (reused.IsOk()) {
			VHAL_CHECK(reused.Value() == accepted.Value());
			VHAL_CHECK_EQ(reused.Value()->GetIoTimeout(), SocketAdapter::DefaultIoTimeoutMs);
			VHAL_CHECK_EQ(reused.Value()->Close(), ResultStatus::ok);
		}

		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// With no connection pending, Accept gives timeout at once with a limit of 0, and after its limit with a longer one.
void TestAcceptWithNothingPendingTimesOut() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(client);
		static_cast<void>(clientRunner);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);

		listener.SetAcceptTimeout(0U);
		uint32 beforeZero = simulatedNowMs;
		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::timeout);
		VHAL_CHECK(simulatedNowMs - beforeZero <= 2U * pairStepMs);

		listener.SetAcceptTimeout(50U);
		uint32 before = simulatedNowMs;
		Result<SocketAdapter *> accepted = listener.Accept();
		VHAL_CHECK(accepted.IsErr());
		VHAL_CHECK_EQ(accepted.Error(), ResultStatus::timeout);
		VHAL_CHECK(simulatedNowMs - before >= 50U);
		static_cast<void>(server);
		listener.Deinitialization();
	});
}


// Port 0 takes a free port that the listener reports, and a listener that is not set up accepts nothing.
void TestListenerReportsItsPort() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		static_cast<void>(clientRunner);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::noConnection);

		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(0U, 2U)), ResultStatus::ok);
		Result<uint16> port = listener.GetLocalPort();
		VHAL_CHECK(port.IsOk());
		if (port.IsOk()) {
			VHAL_CHECK(port.Value() != 0U);
		}

		listener.Deinitialization();
	});
}


// A connection that the client opens is accepted, the bytes go both ways, and the peers are reported with the right addresses.
void TestConnectAcceptReadWriteAndClose() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort port(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(port, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}

		VHAL_CHECK(accepted->IsOpen());
		VHAL_CHECK_EQ(port.WriteString("ping"), ResultStatus::ok);
		ExpectText(*accepted, "ping");
		VHAL_CHECK_EQ(accepted->WriteString("pong"), ResultStatus::ok);
		ExpectText(port, "pong");

		Result<Endpoint> clientPeer = port.GetPeer();
		VHAL_CHECK(clientPeer.IsOk());
		if (clientPeer.IsOk()) {
			VHAL_CHECK(clientPeer.Value().address == addressA);
			VHAL_CHECK_EQ(clientPeer.Value().port, firstPort);
		}

		Result<Endpoint> acceptedPeer = accepted->GetPeer();
		VHAL_CHECK(acceptedPeer.IsOk());
		if (acceptedPeer.IsOk()) {
			VHAL_CHECK(acceptedPeer.Value().address == addressB);
			VHAL_CHECK(acceptedPeer.Value().port != 0U);
		}

		VHAL_CHECK_EQ(accepted->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// An accepted connection is open already, so Open refuses it with invalidParameter and keeps it. Its slot is reused by the next Accept once it
// is closed, and that connection carries the data of the new client.
void TestAcceptedPortRefusesOpenAndSlotIsReused() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		SocketAdapter *slot = AcceptWaiting(listener);
		VHAL_CHECK(slot != nullptr);
		if (slot == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(slot->Open("192.168.1.10", firstPort), ResultStatus::invalidParameter);
		VHAL_CHECK(slot->IsOpen());
		Result<Endpoint> peer = slot->GetPeer();
		VHAL_CHECK(peer.IsOk());

		VHAL_CHECK_EQ(slot->Close(), ResultStatus::ok);
		VHAL_CHECK(!slot->IsOpen());
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);

		ClientPort second(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(second, firstPort), ResultStatus::ok);
		SocketAdapter *reused = AcceptWaiting(listener);
		VHAL_CHECK(reused == slot);
		if (reused == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(second.WriteString("again"), ResultStatus::ok);
		ExpectText(*reused, "again");
		VHAL_CHECK_EQ(reused->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// The pool holds two connections. With both open, Accept gives busy and leaves the third connection in the stack. Closing one slot frees it, and
// the next Accept takes the waiting connection: the tag the third client sent proves which one.
void TestPoolFullGivesBusyAndTakesNothing() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 3U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		ClientPort second(clientRunner);
		ClientPort third(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		VHAL_CHECK_EQ(ConnectClient(second, firstPort), ResultStatus::ok);
		SocketAdapter *slotA = AcceptWaiting(listener);
		SocketAdapter *slotB = AcceptWaiting(listener);
		VHAL_CHECK(slotA != nullptr && slotB != nullptr);
		if (slotA == nullptr || slotB == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(ConnectClient(third, firstPort), ResultStatus::ok);
		VHAL_CHECK_EQ(third.WriteString("C"), ResultStatus::ok);
		listener.SetAcceptTimeout(0U);
		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::busy);

		VHAL_CHECK_EQ(slotA->Close(), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);
		SocketAdapter *slotC = AcceptWaiting(listener);
		VHAL_CHECK(slotC == slotA);
		if (slotC != nullptr) {
			ExpectText(*slotC, "C");
		}

		VHAL_CHECK_EQ(slotB->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(slotC != nullptr ? slotC->Close() : ResultStatus::ok, ResultStatus::ok);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(third.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// Closing the listener stops accepting and frees the port. The accepted connection stays open and carries data, and a new client is refused.
void TestListenerCloseKeepsAcceptedConnections() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::noConnection);
		VHAL_CHECK(listener.GetLocalPort().IsErr());
		VHAL_CHECK_EQ(listener.GetLocalPort().Error(), ResultStatus::noConnection);

		VHAL_CHECK_EQ(first.WriteString("x"), ResultStatus::ok);
		ExpectText(*accepted, "x");
		VHAL_CHECK(accepted->IsOpen());

		ClientPort late(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(late, firstPort), ResultStatus::noConnection);
		VHAL_CHECK_EQ(accepted->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(late.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// A connection that nobody accepted is reset when the listener closes, and the client's read fails.
void TestListenerCloseResetsUnacceptedConnection() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);

		ClientPort port(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(port, firstPort), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);

		std::array<uint8, 4> buffer{};
		Result<uint32> received = port.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(received.IsErr());
		if (received.IsErr()) {
			VHAL_CHECK_EQ(received.Error(), ResultStatus::readError);
		}

		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// Backlog 0 counts as 1: with one connection waiting and not accepted, a second SYN finds no room and gets no answer, so its Open times out.
void TestBacklogZeroCountsAsOne() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 0U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);

		ClientPort second(clientRunner);
		SocketAdapter::Parameters tight;
		tight.connectTimeoutMs = 300U;
		VHAL_CHECK_EQ(second.SetParameters(tight), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Open("192.168.1.10", firstPort), ResultStatus::timeout);

		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted != nullptr) {
			VHAL_CHECK_EQ(accepted->Close(), ResultStatus::ok);
		}

		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// Two listener ports on one interface, on different ports, each take their own connections. A second listener on a port in use is refused
// with addressAlreadyInUse.
void TestTwoListenersOnDifferentPorts() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener first(serverRunner);
		Listener second(serverRunner);
		VHAL_CHECK_EQ(first.SetParameters(ListenParameters(secondPort, 2U)), ResultStatus::ok);
		VHAL_CHECK_EQ(second.SetParameters(ListenParameters(thirdPort, 2U)), ResultStatus::ok);
		VHAL_CHECK_EQ(second.SetParameters(ListenParameters(secondPort, 2U)), ResultStatus::addressAlreadyInUse);
		VHAL_CHECK_EQ(second.SetParameters(ListenParameters(thirdPort, 2U)), ResultStatus::ok);
		first.SetAcceptTimeout(1000U);
		second.SetAcceptTimeout(1000U);

		ClientPort toFirst(clientRunner);
		ClientPort toSecond(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(toFirst, secondPort), ResultStatus::ok);
		VHAL_CHECK_EQ(ConnectClient(toSecond, thirdPort), ResultStatus::ok);

		SocketAdapter *acceptedFirst = AcceptWaiting(first);
		SocketAdapter *acceptedSecond = AcceptWaiting(second);
		VHAL_CHECK(acceptedFirst != nullptr && acceptedSecond != nullptr);
		if (acceptedFirst == nullptr || acceptedSecond == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(toFirst.WriteString("1"), ResultStatus::ok);
		VHAL_CHECK_EQ(toSecond.WriteString("2"), ResultStatus::ok);
		ExpectText(*acceptedFirst, "1");
		ExpectText(*acceptedSecond, "2");

		Result<uint16> firstPortValue = first.GetLocalPort();
		VHAL_CHECK(firstPortValue.IsOk());
		if (firstPortValue.IsOk()) {
			VHAL_CHECK_EQ(firstPortValue.Value(), secondPort);
		}

		VHAL_CHECK_EQ(acceptedFirst->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(acceptedSecond->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(toFirst.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(toSecond.Close(), ResultStatus::ok);
		first.Deinitialization();
		second.Deinitialization();
	});
}


// SetParameters on an open listener closes its accepted-but-unclosed pooled connections first: the client sees them end, and the old port
// refuses new connections.
void TestSetParametersClosesOpenListenerAndConnections() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(thirdPort, 2U)), ResultStatus::ok);
		VHAL_CHECK(!accepted->IsOpen());

		std::array<uint8, 4> buffer{};
		Result<uint32> seen = first.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(seen.IsErr());
		if (seen.IsErr()) {
			VHAL_CHECK_EQ(seen.Error(), ResultStatus::connectionClosed);
		}

		ClientPort late(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(late, firstPort), ResultStatus::noConnection);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(late.Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


// Deinitialization closes the listener and the pooled connections. Their operations refuse with noInit, the client sees the end, and Accept
// refuses too.
void TestDeinitializationClosesEverything() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
		VHAL_CHECK(!accepted->IsOpen());
		std::array<uint8, 4> buffer{};
		Result<uint32> refused = accepted->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(refused.IsErr());
		if (refused.IsErr()) {
			VHAL_CHECK_EQ(refused.Error(), ResultStatus::noInit);
		}

		Result<uint32> seen = first.ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(seen.IsErr());
		if (seen.IsErr()) {
			VHAL_CHECK_EQ(seen.Error(), ResultStatus::connectionClosed);
		}

		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::noInit);
		VHAL_CHECK(listener.GetLocalPort().IsErr());
		VHAL_CHECK_EQ(listener.GetLocalPort().Error(), ResultStatus::noInit);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
	});
}


// A client that closes ends the accepted connection with connectionClosed once its bytes are taken.
void TestClientCloseGivesConnectionClosedOnServer() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);

		ClientPort port(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(port, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}

		VHAL_CHECK_EQ(port.WriteString("end"), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		ExpectText(*accepted, "end");
		std::array<uint8, 4> buffer{};
		Result<uint32> closed = accepted->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(closed.IsErr());
		if (closed.IsErr()) {
			VHAL_CHECK_EQ(closed.Error(), ResultStatus::connectionClosed);
		}

		VHAL_CHECK_EQ(accepted->Close(), ResultStatus::ok);
		listener.Deinitialization();
	});
}


}


// A pooled slot that a listener hands out after the listener was deinitialized and set up again is initialized, as an accepted port is
// (SocketPort::Adopt): the connection it takes can be read and written.
void TestAcceptedPortAfterListenerRestartIsUsable() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);
		ClientPort first(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(first, firstPort), ResultStatus::ok);
		SocketAdapter *accepted = AcceptWaiting(listener);
		VHAL_CHECK(accepted != nullptr);
		if (accepted == nullptr) {
			return;
		}
		VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);

		ClientPort second(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(second, firstPort), ResultStatus::ok);
		SocketAdapter *again = AcceptWaiting(listener);
		VHAL_CHECK(again != nullptr);
		if (again == nullptr) {
			return;
		}
		VHAL_CHECK_EQ(second.WriteString("ping"), ResultStatus::ok);
		ExpectText(*again, "ping");
		VHAL_CHECK_EQ(again->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		static_cast<void>(listener.Deinitialization());
	});
}


// A listener that the stack cannot give a place to is refused with busy, which the port passes on (SocketListenerPort::OpenFailure). The
// server stack has two listeners.
void TestListenerRefusedForLackOfAStackListenerIsBusy() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		static_cast<void>(clientRunner);
		Listener first(serverRunner);
		Listener second(serverRunner);
		Listener third(serverRunner);
		VHAL_CHECK_EQ(first.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		VHAL_CHECK_EQ(second.SetParameters(ListenParameters(secondPort, 2U)), ResultStatus::ok);
		VHAL_CHECK_EQ(third.SetParameters(ListenParameters(thirdPort, 2U)), ResultStatus::busy);
	});
}


// Accept after the listener is closed gives noConnection, even when every pooled slot holds an accepted connection (SocketListenerPort::Accept):
// the closed listener is refused before the slots are looked at.
void TestAcceptAfterCloseIsNoConnectionWithAFullPool() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
		listener.SetAcceptTimeout(1000U);
		ClientPort one(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(one, firstPort), ResultStatus::ok);
		VHAL_CHECK(AcceptWaiting(listener) != nullptr);
		ClientPort two(clientRunner);
		VHAL_CHECK_EQ(ConnectClient(two, firstPort), ResultStatus::ok);
		VHAL_CHECK(AcceptWaiting(listener) != nullptr);

		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(StatusOfAccept(listener), ResultStatus::noConnection);
	});
}


// A listener whose set-up failed after the stack opened its listener still frees the port when it is destroyed (SocketListenerPort destructor):
// the next listener takes the same port.
void TestDestroyedListenerFreesItsPortAfterAFailedSetUp() {
	WithPair([](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		static_cast<void>(clientRunner);
		{
			Listener failing(serverRunner);
			failing.afterPeripheryInitialization = []() -> ResultStatus {
				return ResultStatus::notSupported;
			};
			VHAL_CHECK(failing.SetParameters(ListenParameters(firstPort, 2U)) != ResultStatus::ok);
		}
		Listener later(serverRunner);
		VHAL_CHECK_EQ(later.SetParameters(ListenParameters(firstPort, 2U)), ResultStatus::ok);
	});
}


int main() {
	TestAcceptedPortAfterListenerRestartIsUsable();
	TestListenerRefusedForLackOfAStackListenerIsBusy();
	TestAcceptAfterCloseIsNoConnectionWithAFullPool();
	TestDestroyedListenerFreesItsPortAfterAFailedSetUp();
	TestAcceptWithNothingPendingTimesOut();
	TestListenerReportsItsPort();
	TestConnectAcceptReadWriteAndClose();
	TestAcceptedPortRefusesOpenAndSlotIsReused();
	TestReusedSlotStartsWithDefaultIoTimeout();
	TestPoolFullGivesBusyAndTakesNothing();
	TestListenerCloseKeepsAcceptedConnections();
	TestListenerCloseResetsUnacceptedConnection();
	TestBacklogZeroCountsAsOne();
	TestTwoListenersOnDifferentPorts();
	TestSetParametersClosesOpenListenerAndConnections();
	TestDeinitializationClosesEverything();
	TestClientCloseGivesConnectionClosedOnServer();
	return VhalCheck::Finish("TestSocketListenerPort");
}
