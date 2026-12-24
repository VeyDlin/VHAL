#include "PairRunner.h"
#include "TcpInterfaceTestSupport.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// The socket ports over two of our stacks on one simulated wire, past the limits of the rings and the clock: a write larger than both rings while
// the peer writes as much, the destruction of a connected port with data in its ring, and the timeouts of 0, 1 and the largest value, and a wait
// across the wrap of the clock. Each side's Wait polls the other side (PairRunner.h). The steps advance the simulated time by one millisecond,
// so every wait with a timeout ends whether or not the other side answers.
using namespace InterfaceTest;


namespace {


inline constexpr auto BuildServerStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U, 536U, 536U).TcpListeners(2U).ArpPending(2U);
}


inline constexpr auto BuildClientStack() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 536U, 536U).ArpPending(2U);
}


using ServerStack = TcpIp::Interface<&BuildServerStack>;
using ClientStack = TcpIp::Interface<&BuildClientStack>;
using ServerRunner = PairRunner<ServerStack>;
using ClientRunner = PairRunner<ClientStack>;
using Listener = SocketListenerPort<ServerRunner, 2>;
using ClientPort = SocketPort<ClientRunner>;


constexpr uint16 listenPort = 7300U;
constexpr uint32 pairStepMs = 1U;
constexpr uint32 bulkBytes = 8192U;
constexpr uint32 generousLimitMs = 120000U;


// The server and the client each take one millisecond of the simulated time per step, and poll their own stack.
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
void WithPair(uint32 startMs, Body body) {
	simulatedNowMs = startMs;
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


SocketAdapter::Parameters ConnectParameters(uint32 connectTimeoutMs) {
	SocketAdapter::Parameters parameters;
	parameters.connectTimeoutMs = connectTimeoutMs;
	return parameters;
}


// The byte of the client's stream and of the server's stream at a position.
uint8 ClientByte(std::size_t position) {
	return static_cast<uint8>(position * 7U + 3U);
}


uint8 ServerByte(std::size_t position) {
	return static_cast<uint8>(position * 13U + 5U);
}


// The state of the server's application, which runs inside the client's waits: it reads what came and writes the rest of its bulk, with I/O
// limits of 1 ms, so that no step waits for the client.
struct ServerApplication {
	SocketAdapter *accepted = nullptr;
	std::array<uint8, bulkBytes> out{};
	std::array<uint8, bulkBytes> in{};
	uint32 sent = 0U;
	uint32 received = 0U;
	bool failed = false;
};


// The read and write of the server's application in one step, when its connection is accepted.
void ServerApplicationStep(ServerApplication& application) {
	if (application.accepted == nullptr || application.failed) {
		return;
	}

	if (application.received < bulkBytes) {
		uint32 wanted = bulkBytes - application.received;
		Result<uint32> got = application.accepted->ReadByteArray(application.in.data() + application.received, wanted);
		if (got.IsOk()) {
			application.received = application.received + got.Value();
		} else if (got.Error() != ResultStatus::timeout) {
			application.failed = true;
		}
	}

	// One byte per call: a Write that times out may already have put some bytes in the ring, and the contract does not tell how many, so a
	// one-byte write is either all in or not in at all.
	if (application.sent < bulkBytes) {
		ResultStatus status = application.accepted->WriteByteArray(application.out.data() + application.sent, 1U);
		if (status == ResultStatus::ok) {
			application.sent = application.sent + 1U;
		} else if (status != ResultStatus::timeout) {
			application.failed = true;
		}
	}
}


// A write larger than the rings of both sides, while the peer writes as much. The client's write waits in its runner, and the server's
// application runs in that wait, so each side's writes and reads go on while the other's do. Each side gets every byte of the other, in order,
// and the whole exchange ends within the generous limit: neither side stops for ever.
static void BothSidesWriteLargerThanTheRingsAndReadEverything() {
	ServerApplication application;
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
	auto applicationStep = [&application, &server]() {
		server.Poll();
		ServerApplicationStep(application);
	};
	ClientRunner clientRunner(client, applicationStep);

	Listener listener(serverRunner);
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(listenPort, 2U)), ResultStatus::ok);
	ClientPort port(clientRunner);
	VHAL_CHECK_EQ(port.SetParameters(ConnectParameters(5000U)), ResultStatus::ok);
	port.SetIoTimeout(generousLimitMs);
	VHAL_CHECK_EQ(port.Open("192.168.1.10", listenPort), ResultStatus::ok);
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	application.accepted = accepted.Value();
	application.accepted->SetIoTimeout(1U);

	std::array<uint8, bulkBytes> clientOut{};
	std::array<uint8, bulkBytes> clientIn{};
	for (std::size_t position = 0U; position < bulkBytes; position++) {
		clientOut[position] = ClientByte(position);
		application.out[position] = ServerByte(position);
	}

	uint32 start = simulatedNowMs;
	VHAL_CHECK_EQ(port.WriteByteArray(clientOut.data(), bulkBytes), ResultStatus::ok);

	uint32 clientReceived = 0U;
	while (clientReceived < bulkBytes && !Ticks::Elapsed(simulatedNowMs, start, generousLimitMs)) {
		Result<uint32> got = port.ReadByteArray(clientIn.data() + clientReceived, bulkBytes - clientReceived);
		if (got.IsOk()) {
			clientReceived = clientReceived + got.Value();
		} else {
			VHAL_CHECK(got.Error() == ResultStatus::timeout);
		}
	}

	VHAL_CHECK(!application.failed);
	VHAL_CHECK_EQ(clientReceived, bulkBytes);
	VHAL_CHECK_EQ(application.received, bulkBytes);
	VHAL_CHECK_EQ(application.sent, bulkBytes);
	for (std::size_t position = 0U; position < bulkBytes; position++) {
		VHAL_CHECK_EQ(application.in[position], ClientByte(position));
		VHAL_CHECK_EQ(clientIn[position], ServerByte(position));
	}
	VHAL_CHECK(!Ticks::Elapsed(simulatedNowMs, start, generousLimitMs));
}


// A connected port destroyed with bytes still in its ring: its slot is given back once the old connection has ended, and the peer then reads
// exactly the bytes that the write accepted, and the end of the stream. Until then the one slot of the client is busy, so a new connection waits.
static void DestroyingAConnectedPortFreesItsSlotAndSendsWhatWasWritten() {
	WithPair(1000U, [](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(listenPort, 2U)), ResultStatus::ok);
		SocketAdapter *peer = nullptr;
		{
			ClientPort doomed(clientRunner);
			VHAL_CHECK_EQ(doomed.SetParameters(ConnectParameters(5000U)), ResultStatus::ok);
			VHAL_CHECK_EQ(doomed.Open("192.168.1.10", listenPort), ResultStatus::ok);
			Result<SocketAdapter *> accepted = listener.Accept();
			VHAL_CHECK(accepted.IsOk());
			peer = accepted.Value();
			std::array<uint8, 300U> data{};
			for (std::size_t position = 0U; position < data.size(); position++) {
				data[position] = ClientByte(position);
			}
			VHAL_CHECK_EQ(doomed.WriteByteArray(data.data(), 300U), ResultStatus::ok);
		}

		// The new port takes the slot as soon as the old connection has ended. The loop waits in the runner, so the old one keeps going.
		ClientPort next(clientRunner);
		VHAL_CHECK_EQ(next.SetParameters(ConnectParameters(5000U)), ResultStatus::ok);
		bool opened = false;
		uint32 start = simulatedNowMs;
		while (!opened && !Ticks::Elapsed(simulatedNowMs, start, generousLimitMs)) {
			opened = next.Open("192.168.1.10", listenPort) == ResultStatus::ok;
			if (!opened) {
				static_cast<void>(clientRunner.Wait(1000U, [](ClientStack& stack) -> bool {
					static_cast<void>(stack);
					return false;
				}));
			}
		}

		VHAL_CHECK(opened);
		std::array<uint8, 512U> bytes{};
		uint32 received = 0U;
		ResultStatus ending = ResultStatus::ok;
		while (ending == ResultStatus::ok && !Ticks::Elapsed(simulatedNowMs, start, generousLimitMs)) {
			Result<uint32> got = peer->ReadByteArray(bytes.data(), static_cast<uint32>(bytes.size()));
			if (got.IsOk()) {
				for (uint32 index = 0U; index < got.Value(); index++) {
					VHAL_CHECK_EQ(bytes[index], ClientByte(received + index));
				}
				received = received + got.Value();
			} else {
				ending = got.Error();
			}
		}

		VHAL_CHECK_EQ(received, 300U);
		VHAL_CHECK_EQ(ending, ResultStatus::connectionClosed);
	});
}


// The timeouts of the reads: 0 returns at once, 1 returns within a few milliseconds of the simulated time, and the largest value takes bytes
// that come at once. The connect timeout takes the largest interval the stack allows, and one more is invalidParameter.
static void TimeoutsOfZeroOneAndTheLargestHold() {
	WithPair(1000U, [](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(listenPort, 2U)), ResultStatus::ok);
		ClientPort port(clientRunner);
		VHAL_CHECK_EQ(port.SetParameters(ConnectParameters(TcpIp::MaximumTcpIntervalMs + 1U)), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Open("192.168.1.10", listenPort), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(port.SetParameters(ConnectParameters(TcpIp::MaximumTcpIntervalMs)), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Open("192.168.1.10", listenPort), ResultStatus::ok);
		Result<SocketAdapter *> accepted = listener.Accept();
		VHAL_CHECK(accepted.IsOk());
		SocketAdapter *peer = accepted.Value();
		std::array<uint8, 16U> bytes{};

		// A zero timeout polls the stack once, and the other side's step takes one millisecond of the simulated time at most.
		port.SetIoTimeout(0U);
		uint32 before = simulatedNowMs;
		Result<uint32> none = port.ReadByteArray(bytes.data(), 16U);
		VHAL_CHECK(none.IsErr() && none.Error() == ResultStatus::timeout);
		VHAL_CHECK(!Ticks::Exceeded(simulatedNowMs, before, pairStepMs));

		port.SetIoTimeout(1U);
		before = simulatedNowMs;
		none = port.ReadByteArray(bytes.data(), 16U);
		VHAL_CHECK(none.IsErr() && none.Error() == ResultStatus::timeout);
		VHAL_CHECK(!Ticks::Exceeded(simulatedNowMs, before, 3U));

		std::array<uint8, 4U> sent{ 1U, 2U, 3U, 4U };
		VHAL_CHECK_EQ(peer->WriteByteArray(sent.data(), 4U), ResultStatus::ok);
		port.SetIoTimeout(0xFFFFFFFFU);
		Result<uint32> got = port.ReadByteArray(bytes.data(), 16U);
		VHAL_CHECK(got.IsOk());
		VHAL_CHECK_EQ(got.Value(), 4U);
		for (std::size_t index = 0U; index < 4U; index++) {
			VHAL_CHECK_EQ(bytes[index], sent[index]);
		}
	});
}


// A read that waits across the wrap of the clock ends at its timeout, and not earlier or much later: the wait starts 40 ms before the wrap.
static void ReadWaitEndsAtItsTimeoutAcrossTheClockWrap() {
	WithPair(0xFFFFFFD8U, [](ServerStack& server, ClientStack& client, ServerRunner& serverRunner, ClientRunner& clientRunner) {
		static_cast<void>(server);
		static_cast<void>(client);
		Listener listener(serverRunner);
		VHAL_CHECK_EQ(listener.SetParameters(ListenParameters(listenPort, 2U)), ResultStatus::ok);
		ClientPort port(clientRunner);
		VHAL_CHECK_EQ(port.SetParameters(ConnectParameters(5000U)), ResultStatus::ok);
		VHAL_CHECK_EQ(port.Open("192.168.1.10", listenPort), ResultStatus::ok);
		Result<SocketAdapter *> accepted = listener.Accept();
		VHAL_CHECK(accepted.IsOk());
		port.SetIoTimeout(1000U);
		std::array<uint8, 8U> bytes{};
		uint32 before = simulatedNowMs;
		Result<uint32> none = port.ReadByteArray(bytes.data(), 8U);
		VHAL_CHECK(none.IsErr() && none.Error() == ResultStatus::timeout);
		uint32 elapsed = simulatedNowMs - before;
		VHAL_CHECK(elapsed >= 1000U);
		VHAL_CHECK(elapsed <= 1010U);
	});
}


}


int main() {
	BothSidesWriteLargerThanTheRingsAndReadEverything();
	DestroyingAConnectedPortFreesItsSlotAndSendsWhatWasWritten();
	TimeoutsOfZeroOneAndTheLargestHold();
	ReadWaitEndsAtItsTimeoutAcrossTheClockWrap();
	return VhalCheck::Finish("TestSocketPortRobustness");
}
