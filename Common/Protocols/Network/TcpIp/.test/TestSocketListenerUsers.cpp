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


// The listener port as the HTTP, WebSocket and MQTT servers use it: Accept with the pool full, a connection that the peer resets before Accept,
// GetPeer of a closed connection, and the bytes that came before the peer's FIN. Each test runs on its own pair of stacks (the server listens, the
// client connects), and each side's Wait polls the other side (PairRunner.h).
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildUsersServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildUsersClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).ArpPending(2U);
}


using UsersServerStack = TcpIp::Interface<&BuildUsersServerStack>;
using UsersClientStack = TcpIp::Interface<&BuildUsersClientStack>;
using UsersServerRunner = PairRunner<UsersServerStack>;
using UsersClientRunner = PairRunner<UsersClientStack>;
using UsersListener = SocketListenerPort<UsersServerRunner, 2>;
using UsersClientPort = SocketPort<UsersClientRunner>;


inline constexpr uint16 usersListenPort = 8080U;
inline constexpr uint32 usersStepMs = 1U;


void UsersServerStep(UsersServerStack& server) {
	simulatedNowMs = simulatedNowMs + usersStepMs;
	server.Poll();
}


void UsersClientStep(UsersClientStack& client) {
	simulatedNowMs = simulatedNowMs + usersStepMs;
	client.Poll();
}


// Builds the two stacks and their runners, and runs body with them.
template <typename Body>
void WithUsersPair(Body body) {
	simulatedNowMs = 1000U;
	SimulatedLink serverLink(macA);
	SimulatedLink clientLink(macB);
	SimulatedLink::Connect(serverLink, clientLink);
	UsersServerStack server(serverLink);
	UsersClientStack client(clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	auto clientStep = [&client]() {
		UsersClientStep(client);
	};
	UsersServerRunner serverRunner(server, clientStep);
	auto serverStep = [&server]() {
		UsersServerStep(server);
	};
	UsersClientRunner clientRunner(client, serverStep);
	body(server, client, serverRunner, clientRunner);
}


SocketListenerAdapter::Parameters UsersListenParameters(uint8 backlog) {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = usersListenPort;
	parameters.backlog = backlog;
	return parameters;
}


// Opens the client port to the server's address, and waits for the handshake through the pair.
ResultStatus UsersConnect(UsersClientPort& port) {
	VHAL_CHECK_EQ(port.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	port.SetIoTimeout(2000U);
	return port.Open("192.168.1.10", usersListenPort);
}


// Accept with a timeout of 2 s, so that a connection that is on its way is taken.
Result<SocketAdapter *> UsersAccept(UsersListener& listener) {
	listener.SetAcceptTimeout(2000U);
	return listener.Accept();
}


}


// Three clients, a listener with two pooled connections, and the waiting third one. The pool is full: two accepted connections hold both slots.
// The third connection is established in the stack and waits there, and Accept answers busy without taking it. Closing one accepted connection
// frees its slot, and the next Accept takes the waiting one, with its data.
static void PoolFullAcceptIsBusyUntilSlotFrees() {
	std::printf("accept with the pool full\n");
	WithUsersPair([](UsersServerStack& server, UsersClientStack& client, UsersServerRunner& serverRunner, UsersClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		UsersListener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(UsersListenParameters(2U)), ResultStatus::ok);
		UsersClientPort first(clientRunner);
		UsersClientPort second(clientRunner);
		UsersClientPort third(clientRunner);
		VHAL_CHECK_EQ(UsersConnect(first), ResultStatus::ok);
		VHAL_CHECK_EQ(UsersConnect(second), ResultStatus::ok);
		Result<SocketAdapter *> one = UsersAccept(listener);
		Result<SocketAdapter *> two = UsersAccept(listener);
		VHAL_CHECK(one.IsOk());
		VHAL_CHECK(two.IsOk());

		VHAL_CHECK_EQ(UsersConnect(third), ResultStatus::ok);
		Result<SocketAdapter *> full = UsersAccept(listener);
		VHAL_CHECK(full.IsErr());
		VHAL_CHECK_EQ(full.Error(), ResultStatus::busy);

		VHAL_CHECK_EQ(one.Value()->Close(), ResultStatus::ok);
		Result<SocketAdapter *> waiting = UsersAccept(listener);
		VHAL_CHECK(waiting.IsOk());
		VHAL_CHECK_EQ(third.WriteString("third"), ResultStatus::ok);
		std::array<uint8, 5U> buffer{};
		Result<uint32> received = waiting.Value()->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(received.IsOk());
		VHAL_CHECK_EQ(received.Value(), 5U);
		VHAL_CHECK(std::string_view(reinterpret_cast<const char *>(buffer.data()), received.Value()) == "third");
		VHAL_CHECK_EQ(two.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(waiting.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(third.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	});
}


// A connection that the peer resets while it waits for Accept is not given out: Accept times out, and the slot is free, so the next connection
// is accepted at once.
static void ResetBeforeAcceptIsNeverGivenOut() {
	std::printf("reset before accept\n");
	WithUsersPair([](UsersServerStack& server, UsersClientStack& client, UsersServerRunner& serverRunner, UsersClientRunner& clientRunner) {
		static_cast<void>(server);
		UsersListener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(UsersListenParameters(2U)), ResultStatus::ok);
		Result<TcpIp::TcpSocket> connected = client.ConnectTcp(Endpoint{ addressA, usersListenPort }, TcpIp::TcpSocketSettings{});
		VHAL_CHECK(connected.IsOk());
		TcpIp::TcpSocket socket = connected.Value();
		bool established = clientRunner.Wait(2000U, [socket](UsersClientStack& stack) -> bool {
			Result<TcpIp::TcpStatus> status = stack.StatusOf(socket);
			return status.IsOk() && status.Value().state == TcpIp::TcpState::established;
		});
		VHAL_CHECK(established);
		VHAL_CHECK_EQ(client.AbortTcp(socket), ResultStatus::ok);

		Result<SocketAdapter *> none = UsersAccept(listener);
		VHAL_CHECK(none.IsErr());
		VHAL_CHECK_EQ(none.Error(), ResultStatus::timeout);

		UsersClientPort port(clientRunner);
		VHAL_CHECK_EQ(UsersConnect(port), ResultStatus::ok);
		Result<SocketAdapter *> next = UsersAccept(listener);
		VHAL_CHECK(next.IsOk());
		VHAL_CHECK_EQ(next.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	});
}


// GetPeer names the peer of an open connection on both sides, and reports noConnection once the connection is closed.
static void GetPeerOfOpenAndClosedConnections() {
	std::printf("GetPeer\n");
	WithUsersPair([](UsersServerStack& server, UsersClientStack& client, UsersServerRunner& serverRunner, UsersClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		UsersListener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(UsersListenParameters(2U)), ResultStatus::ok);
		UsersClientPort port(clientRunner);
		VHAL_CHECK_EQ(UsersConnect(port), ResultStatus::ok);
		Result<SocketAdapter *> accepted = UsersAccept(listener);
		VHAL_CHECK(accepted.IsOk());

		Result<Endpoint> peer = accepted.Value()->GetPeer();
		VHAL_CHECK(peer.IsOk());
		VHAL_CHECK(peer.Value().address == addressB);
		VHAL_CHECK(peer.Value().port != 0U);
		Result<Endpoint> serverSide = port.GetPeer();
		VHAL_CHECK(serverSide.IsOk());
		VHAL_CHECK(serverSide.Value().address == addressA);
		VHAL_CHECK_EQ(serverSide.Value().port, usersListenPort);

		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		Result<Endpoint> closed = port.GetPeer();
		VHAL_CHECK(closed.IsErr());
		VHAL_CHECK_EQ(closed.Error(), ResultStatus::noConnection);
		VHAL_CHECK_EQ(accepted.Value()->Close(), ResultStatus::ok);
		Result<Endpoint> acceptedClosed = accepted.Value()->GetPeer();
		VHAL_CHECK(acceptedClosed.IsErr());
		VHAL_CHECK_EQ(acceptedClosed.Error(), ResultStatus::noConnection);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	});
}


// The peer writes five bytes and closes. The server reads the five bytes first, and then the end of the stream as connectionClosed.
static void BytesBeforeFinAreReadBeforeClosed() {
	std::printf("bytes before the peer's FIN\n");
	WithUsersPair([](UsersServerStack& server, UsersClientStack& client, UsersServerRunner& serverRunner, UsersClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		UsersListener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(UsersListenParameters(2U)), ResultStatus::ok);
		UsersClientPort port(clientRunner);
		VHAL_CHECK_EQ(UsersConnect(port), ResultStatus::ok);
		Result<SocketAdapter *> accepted = UsersAccept(listener);
		VHAL_CHECK(accepted.IsOk());

		VHAL_CHECK_EQ(port.WriteString("hello"), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Close(), ResultStatus::ok);
		accepted.Value()->SetIoTimeout(2000U);
		std::array<uint8, 16U> buffer{};
		Result<uint32> first = accepted.Value()->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(first.IsOk());
		VHAL_CHECK_EQ(first.Value(), 5U);
		VHAL_CHECK(std::string_view(reinterpret_cast<const char *>(buffer.data()), first.Value()) == "hello");
		Result<uint32> second = accepted.Value()->ReadByteArray(buffer.data(), static_cast<uint32>(buffer.size()));
		VHAL_CHECK(second.IsErr());
		VHAL_CHECK_EQ(second.Error(), ResultStatus::connectionClosed);
		VHAL_CHECK_EQ(accepted.Value()->Close(), ResultStatus::ok);
		VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	});
}


int main() {
	PoolFullAcceptIsBusyUntilSlotFrees();
	ResetBeforeAcceptIsNeverGivenOut();
	GetPeerOfOpenAndClosedConnections();
	BytesBeforeFinAreReadBeforeClosed();
	return VhalCheck::Finish("TestSocketListenerUsers");
}
