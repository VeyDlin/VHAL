#include "NetworkLoopCases.h"
#include "NetworkLoopCommon.h"
#include "NetworkLoopJobs.h"
#include "NetworkLoopRig.h"
#include <NetworkLoopBoard.h>
#include <OS/Rtos.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>


namespace NetworkLoop {
namespace {


constexpr uint32 roundTrips = 1000U;
constexpr uint32 roundTripLimitMs = 60000U;
constexpr uint32 transferBytes = 1048576U;
constexpr uint32 transferLimitMs = 120000U;
constexpr uint32 laneBytes = 4096U;
constexpr uint32 laneWindowBytes = 512U;
constexpr uint32 laneLimitMs = 120000U;
constexpr uint32 serverLimitMs = 120000U;
constexpr uint32 ioTimeoutMs = 10000U;
constexpr uint32 lossFrameNumber = 50U;
constexpr uint32 minimumFrameCount = 50U;
constexpr std::size_t echoClientWorker = 0U;
constexpr std::size_t echoServerWorker = 1U;
constexpr std::size_t writerWorker = 0U;
constexpr std::size_t readerWorker = 1U;
constexpr std::size_t transferServerWorker = 2U;
constexpr std::size_t laneServerWorker = 4U;
constexpr uint32 bitsPerByte = 8U;
constexpr uint32 hundredths = 100U;
constexpr const char* echoCaseName = "echo one byte";
constexpr const char* transferCaseName = "transfer 1 MB each way";
constexpr const char* lossCaseName = "transfer 1 MB with one frame lost";
constexpr const char* laneCaseName = "four connections in four threads";


// The echo side of a case. It accepts the connections in turn, and sends back each byte that it reads, until each connection has had its bytes.
struct EchoServer {
	EchoListener* listener = nullptr;
	uint32 connections = 0U;
	uint32 bytesPerConnection = 0U;
	std::atomic<bool> failed{ false };
	uint8 buffer[pieceBytes]{};
};


// The client of the round trips: one byte written and read back, with the time of each round trip.
struct RoundTrip {
	ClientPort* port = nullptr;
	uint32 completed = 0U;
	bool failed = false;
	uint32 samplesUs[roundTrips]{};
};


// The client of the transfer: a writer and a reader on one port, and what the reader found. startUs is set before the writer starts.
struct Transfer {
	ClientPort* port = nullptr;
	int64 startUs = 0;
	uint32 seed = 0U;
	std::atomic<uint32> received{ 0U };
	std::atomic<uint32> mismatches{ 0U };
	std::atomic<bool> writeFailed{ false };
	std::atomic<bool> readFailed{ false };
	std::atomic<uint32> elapsedUs{ 0U };
	uint8 writeBuffer[pieceBytes]{};
	uint8 readBuffer[pieceBytes]{};
};


EchoServer echoServer;
RoundTrip roundTrip;
Transfer transfer;
std::atomic<uint32> openNow{ 0U };
std::atomic<uint32> openMaximum{ 0U };


// Accepts the connections of echoServer in turn, and echoes each of them. A failure stops it, and so does the close of the listener.
void EchoServerJob(void* argument) {
	EchoServer* server = static_cast<EchoServer*>(argument);
	for (uint32 index = 0U; index < server->connections && !server->failed.load(); index++) {
		Result<SocketAdapter*> accepted = server->listener->Accept();
		if (accepted.IsErr()) {
			server->failed.store(true);
			return;
		}

		SocketAdapter* connection = accepted.Value();
		uint32 total = 0U;
		while (total < server->bytesPerConnection) {
			uint32 want = std::min(pieceBytes, server->bytesPerConnection - total);
			Result<uint32> got = connection->ReadByteArray(server->buffer, want);
			if (got.IsErr() || got.Value() == 0U) {
				server->failed.store(true);
				break;
			}

			if (connection->WriteByteArray(server->buffer, got.Value()) != ResultStatus::ok) {
				server->failed.store(true);
				break;
			}

			total += got.Value();
		}

		static_cast<void>(connection->Close());
	}
}


// Sends one byte, reads it back, and times the round trip, roundTrips times.
void RoundTripJob(void* argument) {
	RoundTrip* trip = static_cast<RoundTrip*>(argument);
	trip->failed = true;
	if (trip->port->Open(serverHost, echoServicePort) != ResultStatus::ok) {
		return;
	}

	trip->failed = false;
	for (uint32 round = 0U; round < roundTrips; round++) {
		uint8 byte = PatternByte(0U, round);
		int64 started = NetworkLoopBoard::NowUs();
		if (trip->port->WriteByteArray(&byte, 1U) != ResultStatus::ok) {
			trip->failed = true;
			break;
		}

		uint8 reply = 0U;
		Result<uint32> got = trip->port->ReadByteArray(&reply, 1U);
		int64 finished = NetworkLoopBoard::NowUs();
		if (got.IsErr() || got.Value() != 1U || reply != byte) {
			trip->failed = true;
			break;
		}

		trip->samplesUs[round] = static_cast<uint32>(finished - started);
		trip->completed = round + 1U;
	}

	static_cast<void>(trip->port->Close());
}


// Writes transferBytes of the pattern of the transfer's seed, piece by piece.
void TransferWriteJob(void* argument) {
	Transfer* stream = static_cast<Transfer*>(argument);
	uint32 offset = 0U;
	while (offset < transferBytes) {
		uint32 piece = std::min(pieceBytes, transferBytes - offset);
		for (uint32 index = 0U; index < piece; index++) {
			stream->writeBuffer[index] = PatternByte(stream->seed, offset + index);
		}

		if (stream->port->WriteByteArray(stream->writeBuffer, piece) != ResultStatus::ok) {
			stream->writeFailed.store(true);
			return;
		}

		offset += piece;
	}
}


// Reads the echo of transferBytes, and checks every byte against the pattern. It records the time from the start to the last byte.
void TransferReadJob(void* argument) {
	Transfer* stream = static_cast<Transfer*>(argument);
	uint32 offset = 0U;
	while (offset < transferBytes) {
		uint32 want = std::min(pieceBytes, transferBytes - offset);
		Result<uint32> got = stream->port->ReadByteArray(stream->readBuffer, want);
		if (got.IsErr() || got.Value() == 0U) {
			stream->readFailed.store(true);
			break;
		}

		for (uint32 index = 0U; index < got.Value(); index++) {
			if (stream->readBuffer[index] != PatternByte(stream->seed, offset + index)) {
				stream->mismatches.fetch_add(1U);
			}
		}

		offset += got.Value();
		stream->received.store(offset);
	}

	stream->elapsedUs.store(static_cast<uint32>(NetworkLoopBoard::NowUs() - stream->startUs));
}


// One client of the four-lane case. It writes and reads at once, so that the echo always has room: it keeps at most laneWindowBytes unread.
void LaneJob(void* argument) {
	Lane* lane = static_cast<Lane*>(argument);
	lane->matched.store(false);
	lane->opened.store(lane->port.Open(serverHost, echoServicePort));
	if (lane->opened.load() != ResultStatus::ok) {
		return;
	}

	uint32 open = openNow.fetch_add(1U) + 1U;
	if (open > openMaximum.load()) {
		openMaximum.store(open);
	}

	bool good = true;
	uint32 sent = 0U;
	uint32 received = 0U;
	while (good && received < laneBytes) {
		if (sent < laneBytes && sent - received <= laneWindowBytes) {
			uint32 piece = std::min(pieceBytes, laneBytes - sent);
			for (uint32 index = 0U; index < piece; index++) {
				lane->writeBuffer[index] = PatternByte(lane->seed, sent + index);
			}

			good = lane->port.WriteByteArray(lane->writeBuffer, piece) == ResultStatus::ok;
			sent += piece;
		}

		if (good) {
			uint32 want = std::min(pieceBytes, sent - received);
			Result<uint32> got = lane->port.ReadByteArray(lane->readBuffer, want);
			if (got.IsErr() || got.Value() == 0U) {
				good = false;
			} else {
				for (uint32 index = 0U; index < got.Value(); index++) {
					if (lane->readBuffer[index] != PatternByte(lane->seed, received + index)) {
						good = false;
					}
				}

				received += got.Value();
			}
		}
	}

	lane->matched.store(good);
	openNow.fetch_sub(1U);
	static_cast<void>(lane->port.Close());
}


// Prints the numbers of a transfer: its rate in Mbit/s each way, and the calls and the rounds of the two runners since the given counts.
void PrintTransferNumbers(uint32 elapsedUs, uint32 clientCalls, uint32 serverCalls, uint32 clientRounds, uint32 serverRounds) {
	uint32 rate = elapsedUs == 0U ? 0U : (transferBytes * bitsPerByte * hundredths) / elapsedUs;
	Out() << "  rate " << rate / hundredths << "." << (rate % hundredths < 10U ? "0" : "") << rate % hundredths << " Mbit/s each way, " << elapsedUs / 1000U << " ms" << Console::endl;
	Out() << "  stack calls: client " << clientCalls << ", server " << serverCalls << "; runner rounds: client " << clientRounds << ", server " << serverRounds << Console::endl;
}


}


bool ListenForEcho() {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = echoServicePort;
	parameters.backlog = 4U;
	return rig.echoListener.SetParameters(parameters) == ResultStatus::ok;
}


bool PrepareClient(ClientPort& port) {
	if (port.SetParameters(SocketAdapter::Parameters()) != ResultStatus::ok) {
		return false;
	}

	port.SetIoTimeout(ioTimeoutMs);
	return true;
}


void RunEchoCase() {
	if (!ListenForEcho() || !PrepareClient(rig.echoPort)) {
		Fail(echoCaseName, "the listener or the client port did not start");
		return;
	}

	echoServer.listener = &rig.echoListener;
	echoServer.connections = 1U;
	echoServer.bytesPerConnection = roundTrips;
	echoServer.failed.store(false);
	roundTrip.port = &rig.echoPort;
	roundTrip.completed = 0U;
	roundTrip.failed = false;
	if (!StartJobOn(echoServerWorker, EchoServerJob, &echoServer) || !StartJobOn(echoClientWorker, RoundTripJob, &roundTrip)) {
		Fail(echoCaseName, "no free worker");
		return;
	}

	bool clientDone = WaitForJob(echoClientWorker, roundTripLimitMs);
	bool serverDone = WaitForJob(echoServerWorker, serverLimitMs);
	if (!clientDone) {
		static_cast<void>(rig.echoPort.Close());
		static_cast<void>(rig.echoListener.Close());
		Out() << "  round trips completed: " << roundTrip.completed << " of " << roundTrips << Console::endl;
		Fail(echoCaseName, "the client did not finish its round trips");
		return;
	}

	std::sort(roundTrip.samplesUs, roundTrip.samplesUs + roundTrip.completed);
	uint32 median = roundTrip.completed == 0U ? 0U : roundTrip.samplesUs[roundTrip.completed / 2U];
	uint32 largest = roundTrip.completed == 0U ? 0U : roundTrip.samplesUs[roundTrip.completed - 1U];
	Out() << "  " << roundTrip.completed << " round trips, median " << median << " us, largest " << largest << " us" << Console::endl;
	if (roundTrip.failed || roundTrip.completed != roundTrips) {
		Fail(echoCaseName, "a round trip failed or a byte came back wrong");
		return;
	}

	if (!serverDone || echoServer.failed.load()) {
		Fail(echoCaseName, "the echo side failed");
		return;
	}

	Pass(echoCaseName);
}


void RunTransfer(const char* name, bool lose) {
	if (!ListenForEcho() || !PrepareClient(rig.echoPort)) {
		Fail(name, "the listener or the client port did not start");
		return;
	}

	echoServer.listener = &rig.echoListener;
	echoServer.connections = 1U;
	echoServer.bytesPerConnection = transferBytes;
	echoServer.failed.store(false);
	transfer.port = &rig.echoPort;
	transfer.seed = 1U;
	transfer.received.store(0U);
	transfer.mismatches.store(0U);
	transfer.writeFailed.store(false);
	transfer.readFailed.store(false);
	transfer.elapsedUs.store(0U);
	rig.clientLink.Lose(0U, lose ? lossFrameNumber : 0U);
	uint32 clientCalls = rig.clientRunner.CallCount();
	uint32 serverCalls = rig.serverRunner.CallCount();
	uint32 clientRounds = rig.clientRunner.RoundCount();
	uint32 serverRounds = rig.serverRunner.RoundCount();
	if (!StartJobOn(transferServerWorker, EchoServerJob, &echoServer)) {
		Fail(name, "no free worker");
		return;
	}

	if (rig.echoPort.Open(serverHost, echoServicePort) != ResultStatus::ok) {
		static_cast<void>(rig.echoListener.Close());
		static_cast<void>(WaitForJob(transferServerWorker, serverLimitMs));
		Fail(name, "the client did not connect");
		return;
	}

	transfer.startUs = NetworkLoopBoard::NowUs();
	if (!StartJobOn(readerWorker, TransferReadJob, &transfer) || !StartJobOn(writerWorker, TransferWriteJob, &transfer)) {
		static_cast<void>(rig.echoPort.Close());
		Fail(name, "no free worker");
		return;
	}

	bool writerDone = WaitForJob(writerWorker, transferLimitMs);
	bool readerDone = WaitForJob(readerWorker, transferLimitMs);
	static_cast<void>(rig.echoPort.Close());
	bool serverDone = WaitForJob(transferServerWorker, serverLimitMs);
	uint32 frames = rig.clientLink.SentCount();
	uint32 dropped = rig.clientLink.DroppedCount();
	uint32 received = transfer.received.load();
	uint32 mismatches = transfer.mismatches.load();
	PrintTransferNumbers(transfer.elapsedUs.load(), rig.clientRunner.CallCount() - clientCalls, rig.serverRunner.CallCount() - serverCalls,
		rig.clientRunner.RoundCount() - clientRounds, rig.serverRunner.RoundCount() - serverRounds);
	Out() << "  received " << received << " of " << transferBytes << " bytes, " << mismatches << " mismatched, frames sent " << frames << ", dropped " << dropped << Console::endl;
	if (!writerDone || !readerDone || transfer.writeFailed.load() || transfer.readFailed.load()) {
		Fail(name, "the transfer did not finish");
		return;
	}

	if (received != transferBytes || mismatches != 0U) {
		Fail(name, "bytes are missing or differ from what was sent");
		return;
	}

	if (!serverDone || echoServer.failed.load()) {
		Fail(name, "the echo side failed");
		return;
	}

	if (lose && (frames < minimumFrameCount || dropped != 1U)) {
		Fail(name, "the link did not lose exactly one frame of the transfer");
		return;
	}

	Pass(name);
}


void RunTransferCase() {
	RunTransfer(transferCaseName, false);
}


void RunTransferWithLossCase() {
	RunTransfer(lossCaseName, true);
}


void RunFourConnectionsCase() {
	if (!ListenForEcho()) {
		Fail(laneCaseName, "the listener did not start");
		return;
	}

	echoServer.listener = &rig.echoListener;
	echoServer.connections = static_cast<uint32>(laneCount);
	echoServer.bytesPerConnection = laneBytes;
	echoServer.failed.store(false);
	openNow.store(0U);
	openMaximum.store(0U);
	for (std::size_t index = 0U; index < laneCount; index++) {
		if (!PrepareClient(rig.lanes[index].port)) {
			Fail(laneCaseName, "a client port did not start");
			return;
		}

		rig.lanes[index].seed = static_cast<uint32>(index + 1U);
		rig.lanes[index].matched.store(false);
	}

	if (!StartJobOn(laneServerWorker, EchoServerJob, &echoServer)) {
		Fail(laneCaseName, "no free worker");
		return;
	}

	bool started = true;
	for (std::size_t index = 0U; index < laneCount; index++) {
		started = StartJobOn(index, LaneJob, &rig.lanes[index]) && started;
	}

	if (!started) {
		static_cast<void>(rig.echoListener.Close());
		Fail(laneCaseName, "no free worker");
		return;
	}

	uint32 matched = 0U;
	for (std::size_t index = 0U; index < laneCount; index++) {
		static_cast<void>(WaitForJob(index, laneLimitMs));
		if (rig.lanes[index].matched.load()) {
			matched++;
		} else {
			Out() << "  connection " << index << ": Open() gave " << static_cast<uint32>(rig.lanes[index].opened.load()) << Console::endl;
		}
	}

	bool serverDone = WaitForJob(laneServerWorker, serverLimitMs);
	Out() << "  " << matched << " of " << laneCount << " connections returned all " << laneBytes << " bytes, at most " << openMaximum.load() << " open at once" << Console::endl;
	if (matched != laneCount || !serverDone || echoServer.failed.load()) {
		Fail(laneCaseName, "a connection failed or a byte came back wrong");
		return;
	}

	Pass(laneCaseName);
}


}
