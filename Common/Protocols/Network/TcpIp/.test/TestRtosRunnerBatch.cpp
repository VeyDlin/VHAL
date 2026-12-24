#include "BatchSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
#include <Protocols/Network/TcpIp/SocketListenerPort.h>
#include <Protocols/Network/TcpIp/SocketPort.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <thread>


// Blocks of frames, as USB CDC-NCM delivers them: two stacks over BatchLink, each runner calls its link's Process() in its work function. A
// megabyte goes from the client to the server over one connection, and the rate is checked against one frame per poll interval. A caller that
// shares the runner of a flood gets its turn in each pass.
using namespace RunnerTest;


namespace {


constexpr std::size_t transferBytes = 1024U * 1024U;
constexpr std::size_t pieceBytes = 4096U;
constexpr std::size_t framePayloadBytes = 1460U;
constexpr uint32 pollIntervalMs = 2U;
constexpr uint32 ioTimeoutMs = 20000U;


uint8 PatternByte(std::size_t index) {
	return static_cast<uint8>(index * 7U + 3U);
}


struct Transfer {
	BatchClientPort *port = nullptr;
	BatchListener *listener = nullptr;
	std::atomic<bool> clientOpened{ false };
	std::atomic<bool> serverDone{ false };
	std::atomic<bool> matched{ false };
	std::atomic<int64> startUs{ 0 };
	std::atomic<int64> endUs{ 0 };
};


void RunServer(Transfer *transfer) {
	Result<SocketAdapter *> accepted = transfer->listener->Accept();
	bool ok = accepted.IsOk();
	std::array<uint8, pieceBytes> piece{};
	std::size_t received = 0U;
	while (ok && received < transferBytes) {
		uint32 want = static_cast<uint32>(std::min(pieceBytes, transferBytes - received));
		Result<uint32> got = accepted.Value()->ReadByteArray(piece.data(), want);
		if (got.IsErr() || got.Value() == 0U) {
			ok = false;
			break;
		}

		for (uint32 index = 0U; index < got.Value(); index++) {
			if (piece[index] != PatternByte(received + index)) {
				ok = false;
			}
		}

		received = received + got.Value();
	}

	transfer->endUs.store(MicrosecondsNow());
	transfer->matched.store(ok && received == transferBytes);
	transfer->serverDone.store(true);
}


void RunClient(Transfer *transfer) {
	transfer->startUs.store(MicrosecondsNow());
	bool ok = transfer->port->Open("192.168.1.10", servicePort) == ResultStatus::ok;
	transfer->clientOpened.store(ok);
	std::array<uint8, pieceBytes> piece{};
	std::size_t sent = 0U;
	while (ok && sent < transferBytes) {
		std::size_t count = std::min(pieceBytes, transferBytes - sent);
		for (std::size_t index = 0U; index < count; index++) {
			piece[index] = PatternByte(sent + index);
		}

		if (transfer->port->WriteByteArray(piece.data(), static_cast<uint32>(count)) != ResultStatus::ok) {
			ok = false;
			break;
		}

		sent = sent + count;
	}
}


void MegabyteOverBlockedLinkAtTheRateOfTheRunner() {
	BatchLink *serverLink = new BatchLink(macServer);
	BatchLink *clientLink = new BatchLink(macClient);
	BatchLink::Connect(*serverLink, *clientLink);
	batchServerLink = serverLink;
	batchClientLink = clientLink;

	BatchServerStack& server = *new BatchServerStack(*serverLink);
	BatchClientStack& client = *new BatchClientStack(*clientLink);
	VHAL_CHECK_EQ(server.SetAddress(addressServer, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(client.SetAddress(addressClient, netmask24, noAddress), ResultStatus::ok);
	BatchServerRunner& serverRunner = *new BatchServerRunner(server);
	BatchClientRunner& clientRunner = *new BatchClientRunner(client);
	serverRunner.SetWork(Callback::Function<void()>(&ProcessServerBlock));
	clientRunner.SetWork(Callback::Function<void()>(&ProcessClientBlock));
	VHAL_CHECK_EQ(serverRunner.Start(), ResultStatus::ok);
	VHAL_CHECK_EQ(clientRunner.Start(), ResultStatus::ok);

	Transfer *transfer = new Transfer();
	transfer->listener = new BatchListener(serverRunner);
	SocketListenerAdapter::Parameters parameters;
	parameters.port = servicePort;
	parameters.backlog = 2U;
	VHAL_CHECK_EQ(transfer->listener->SetParameters(parameters), ResultStatus::ok);
	transfer->listener->SetAcceptTimeout(20000U);
	transfer->port = new BatchClientPort(clientRunner);
	VHAL_CHECK_EQ(transfer->port->SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	transfer->port->SetIoTimeout(ioTimeoutMs);

	std::thread(RunServer, transfer).detach();
	std::thread(RunClient, transfer).detach();

	int64 limitUs = MicrosecondsNow() + 60000000;
	while (!transfer->serverDone.load() && MicrosecondsNow() < limitUs) {
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}

	VHAL_CHECK(transfer->serverDone.load());
	VHAL_CHECK(transfer->clientOpened.load());
	VHAL_CHECK(transfer->matched.load());
	if (!transfer->serverDone.load()) {
		return;
	}

	double seconds = static_cast<double>(transfer->endUs.load() - transfer->startUs.load()) / 1000000.0;
	double rate = static_cast<double>(transferBytes) / seconds;
	double oneFramePerPoll = static_cast<double>(framePayloadBytes) * 1000.0 / static_cast<double>(pollIntervalMs);
	std::printf("1 MB over the block link: %.3f s, %.2f MB/s; one frame per poll interval gives %.2f MB/s (ten times is %.2f MB/s)\n",
		seconds, rate / 1000000.0, oneFramePerPoll / 1000000.0, 10.0 * oneFramePerPoll / 1000000.0);
	VHAL_CHECK(rate >= 10.0 * oneFramePerPoll);
}


}


int main() {
	MegabyteOverBlockedLinkAtTheRateOfTheRunner();
	CheckCallerGetsItsTurnInAFlood("1000 Hz");

	VhalCheck::ExitNow("TestRtosRunnerBatch");
}
