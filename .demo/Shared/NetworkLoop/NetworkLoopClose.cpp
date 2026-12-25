#include "NetworkLoopCases.h"
#include "NetworkLoopCommon.h"
#include "NetworkLoopJobs.h"
#include "NetworkLoopRig.h"
#include <NetworkLoopBoard.h>
#include <OS/Rtos.h>
#include <chrono>


namespace NetworkLoop {
namespace {


constexpr uint32 closeAfterMs = 200U;
constexpr uint32 endLimitMs = 5000U;
constexpr uint32 ioTimeoutMs = 10000U;
constexpr int64 promptUs = 2000000;
constexpr std::size_t readWorker = 0U;
constexpr std::size_t acceptWorker = 1U;
constexpr std::size_t receiveWorker = 2U;
constexpr const char* readCaseName = "close during read";
constexpr const char* acceptCaseName = "close during accept";
constexpr const char* receiveCaseName = "close during receive";


// A waiting call of a job: what it returned, and when it returned.
struct ReadEnd {
	ClientPort* port = nullptr;
	ResultStatus status = ResultStatus::ok;
	int64 endUs = 0;
	uint8 buffer[16]{};
};


struct AcceptEnd {
	EchoListener* listener = nullptr;
	ResultStatus status = ResultStatus::ok;
	int64 endUs = 0;
};


struct ReceiveEnd {
	DatagramClient* socket = nullptr;
	ResultStatus status = ResultStatus::ok;
	int64 endUs = 0;
	uint8 buffer[64]{};
};


ReadEnd readEnd;
AcceptEnd acceptEnd;
ReceiveEnd receiveEnd;


void ReadJob(void* argument) {
	ReadEnd* end = static_cast<ReadEnd*>(argument);
	Result<uint32> got = end->port->ReadByteArray(end->buffer, static_cast<uint32>(sizeof(end->buffer)));
	end->status = got.IsErr() ? got.Error() : ResultStatus::ok;
	end->endUs = NetworkLoopBoard::NowUs();
}


void AcceptJob(void* argument) {
	AcceptEnd* end = static_cast<AcceptEnd*>(argument);
	Result<SocketAdapter*> accepted = end->listener->Accept();
	end->status = accepted.IsErr() ? accepted.Error() : ResultStatus::ok;
	end->endUs = NetworkLoopBoard::NowUs();
	if (accepted.IsOk()) {
		static_cast<void>(accepted.Value()->Close());
	}
}


void ReceiveJob(void* argument) {
	ReceiveEnd* end = static_cast<ReceiveEnd*>(argument);
	Result<DatagramAdapter::Datagram> received = end->socket->ReceiveFrom(end->buffer);
	end->status = received.IsErr() ? received.Error() : ResultStatus::ok;
	end->endUs = NetworkLoopBoard::NowUs();
}


// Gives the verdict of one close case: the wait must end with the expected status, and soon after the close.
void Judge(const char* name, bool finished, ResultStatus status, ResultStatus expected, int64 endUs, int64 closedUs) {
	int64 elapsed = endUs - closedUs;
	Out() << "  the wait ended " << static_cast<uint32>(elapsed) << " us after the close" << Console::endl;
	if (!finished) {
		Fail(name, "the wait did not end after the close");
		return;
	}

	if (status != expected) {
		Fail(name, "the wait ended with an unexpected status");
		return;
	}

	if (elapsed > promptUs) {
		Fail(name, "the wait ended late");
		return;
	}

	Pass(name);
}


void RunCloseRead() {
	if (!ListenForEcho() || !PrepareClient(rig.closePort)) {
		Fail(readCaseName, "the listener or the client port did not start");
		return;
	}

	if (rig.closePort.Open(serverHost, echoServicePort) != ResultStatus::ok) {
		Fail(readCaseName, "the client did not connect");
		return;
	}

	Result<SocketAdapter*> accepted = rig.echoListener.Accept();
	if (accepted.IsErr()) {
		static_cast<void>(rig.closePort.Close());
		Fail(readCaseName, "the server did not accept");
		return;
	}

	readEnd.port = &rig.closePort;
	readEnd.status = ResultStatus::ok;
	readEnd.endUs = 0;
	if (!StartJobOn(readWorker, ReadJob, &readEnd)) {
		Fail(readCaseName, "no free worker");
		return;
	}

	OS::Rtos::Sleep(std::chrono::milliseconds(closeAfterMs));
	int64 closedUs = NetworkLoopBoard::NowUs();
	static_cast<void>(rig.closePort.Close());
	bool finished = WaitForJob(readWorker, endLimitMs);
	static_cast<void>(accepted.Value()->Close());
	Judge(readCaseName, finished, readEnd.status, ResultStatus::connectionClosed, readEnd.endUs, closedUs);
}


void RunCloseAccept() {
	if (!ListenForEcho()) {
		Fail(acceptCaseName, "the listener did not start");
		return;
	}

	acceptEnd.listener = &rig.echoListener;
	acceptEnd.status = ResultStatus::ok;
	acceptEnd.endUs = 0;
	if (!StartJobOn(acceptWorker, AcceptJob, &acceptEnd)) {
		Fail(acceptCaseName, "no free worker");
		return;
	}

	OS::Rtos::Sleep(std::chrono::milliseconds(closeAfterMs));
	int64 closedUs = NetworkLoopBoard::NowUs();
	static_cast<void>(rig.echoListener.Close());
	bool finished = WaitForJob(acceptWorker, endLimitMs);
	Judge(acceptCaseName, finished, acceptEnd.status, ResultStatus::noConnection, acceptEnd.endUs, closedUs);
}


void RunCloseReceive() {
	DatagramAdapter::Parameters parameters;
	parameters.localPort = datagramLocalPort;
	if (rig.datagram.SetParameters(parameters) != ResultStatus::ok) {
		Fail(receiveCaseName, "the datagram port did not open");
		return;
	}

	rig.datagram.SetIoTimeout(ioTimeoutMs);
	receiveEnd.socket = &rig.datagram;
	receiveEnd.status = ResultStatus::ok;
	receiveEnd.endUs = 0;
	if (!StartJobOn(receiveWorker, ReceiveJob, &receiveEnd)) {
		Fail(receiveCaseName, "no free worker");
		return;
	}

	OS::Rtos::Sleep(std::chrono::milliseconds(closeAfterMs));
	int64 closedUs = NetworkLoopBoard::NowUs();
	static_cast<void>(rig.datagram.Close());
	bool finished = WaitForJob(receiveWorker, endLimitMs);
	Judge(receiveCaseName, finished, receiveEnd.status, ResultStatus::noConnection, receiveEnd.endUs, closedUs);
}


}


void RunCloseCases() {
	RunCloseRead();
	RunCloseAccept();
	RunCloseReceive();
}


}
