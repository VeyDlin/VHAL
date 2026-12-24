#include "RtosRunnerSupport.h"
#include <Protocols/Network/TcpIp/RtosRunner.h>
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
#include <thread>
#include <vector>


// Byte transfers between two stacks, each with a runner and its thread. Four client ports sit in four threads, each with its own connection
// of 4096 bytes, and one listener thread accepts the four connections in turn and echoes each of them. Every client compares what comes back with
// what it sent, and the test's own thread makes the checks.
using namespace RunnerTest;


namespace {


constexpr std::size_t laneCount = 4U;
constexpr std::size_t laneBytes = 4096U;
constexpr std::size_t pieceBytes = 256U;
constexpr uint32 ioTimeoutMs = 5000U;
constexpr int64 limitUs = 20000000;


// The bytes of one lane: byte i of lane n has the value (n * 37 + i * 7) mod 256.
uint8 PatternByte(std::size_t lane, std::size_t index) {
	return static_cast<uint8>(lane * 37U + index * 7U);
}


struct Lane {
	ClientPort *port = nullptr;
	std::size_t index = 0U;
	std::atomic<bool> finished{ false };
	std::atomic<bool> matched{ false };
};


void RunLane(Lane *lane) {
	std::array<uint8, laneBytes> sent{};
	for (std::size_t index = 0U; index < laneBytes; index++) {
		sent[index] = PatternByte(lane->index, index);
	}

	bool ok = lane->port->Open("192.168.1.10", servicePort) == ResultStatus::ok;
	ok = ok && lane->port->WriteByteArray(sent.data(), static_cast<uint32>(laneBytes)) == ResultStatus::ok;

	std::array<uint8, laneBytes> echoed{};
	std::size_t received = 0U;
	while (ok && received < laneBytes) {
		Result<uint32> got = lane->port->ReadByteArray(echoed.data() + received, static_cast<uint32>(laneBytes - received));
		if (got.IsErr() || got.Value() == 0U) {
			ok = false;
			break;
		}

		received = received + got.Value();
	}

	lane->matched.store(ok && received == laneBytes && std::equal(sent.begin(), sent.end(), echoed.begin()));
	static_cast<void>(lane->port->Close());
	lane->finished.store(true);
}


// The listener's thread: it accepts a connection, echoes it piece by piece until laneBytes have come back, and goes on with the next one.
struct Echo4 {
	ServerListener *listener = nullptr;
	std::atomic<bool> finished{ false };
	std::atomic<bool> failed{ false };
};


void RunEcho4(Echo4 *echo) {
	std::array<uint8, pieceBytes> piece{};
	for (std::size_t lane = 0U; lane < laneCount; lane++) {
		Result<SocketAdapter *> accepted = echo->listener->Accept();
		if (accepted.IsErr()) {
			echo->failed.store(true);
			break;
		}

		SocketAdapter *connection = accepted.Value();
		std::size_t total = 0U;
		while (total < laneBytes) {
			uint32 want = static_cast<uint32>(std::min(pieceBytes, laneBytes - total));
			Result<uint32> got = connection->ReadByteArray(piece.data(), want);
			if (got.IsErr() || got.Value() == 0U) {
				echo->failed.store(true);
				break;
			}

			if (connection->WriteByteArray(piece.data(), got.Value()) != ResultStatus::ok) {
				echo->failed.store(true);
				break;
			}

			total = total + got.Value();
		}

		if (echo->failed.load()) {
			break;
		}
	}

	echo->finished.store(true);
}


void FourClientsAndOneListenerCopyEveryByte() {
	RunnerPair<> *pair = new RunnerPair<>(true, true);
	pair->Start();
	ServerListener *listener = ListenOnServicePort(pair->serverRunner);

	Echo4 *echo = new Echo4();
	echo->listener = listener;
	std::thread(RunEcho4, echo).detach();

	std::array<Lane *, laneCount> lanes{};
	for (std::size_t index = 0U; index < laneCount; index++) {
		lanes[index] = new Lane();
		lanes[index]->index = index;
		lanes[index]->port = MakeClientPort(pair->clientRunner, ioTimeoutMs);
		std::thread(RunLane, lanes[index]).detach();
	}

	int64 startUs = MicrosecondsNow();
	bool allFinished = false;
	while (!allFinished && MicrosecondsNow() - startUs < limitUs) {
		allFinished = true;
		for (std::size_t index = 0U; index < laneCount; index++) {
			allFinished = allFinished && lanes[index]->finished.load();
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}

	VHAL_CHECK(allFinished);
	VHAL_CHECK(echo->finished.load());
	VHAL_CHECK(!echo->failed.load());
	for (std::size_t index = 0U; index < laneCount; index++) {
		VHAL_CHECK(lanes[index]->matched.load());
	}
}


}


int main() {
	FourClientsAndOneListenerCopyEveryByte();

	VhalCheck::ExitNow("TestRtosRunnerTransfer");
}
