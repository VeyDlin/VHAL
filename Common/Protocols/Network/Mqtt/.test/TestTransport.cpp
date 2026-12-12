// The transport concepts and the socket transport. The concept checks are static_asserts: a type that misses an operation, or returns
// another type from one, must not satisfy Connection or Transport. SocketTransport runs over the scripted socket of the WebSocket
// tests, and the checks cover the pass-through of open, close and write, and the read mapping: a timeout is 0 bytes, a closed peer is
// noConnection, and a timeout of 0 never waits.
#include "FakeTransport.h"
#include "ScriptedSocket.h"
#include <Protocols/Network/Mqtt/SocketTransport.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <TestRunner.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>


namespace {


// A transport with every operation of Transport. The concept checks below change one operation at a time.
struct CompleteTransport {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Every operation except Open().
struct WithoutOpen {
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Every operation except Read().
struct WithoutRead {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
};


// Every operation except Write().
struct WithoutWrite {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Every operation except Close().
struct WithoutClose {
	ResultStatus Open(const char* host, uint16 port);
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Every operation except IsOpen().
struct WithoutIsOpen {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// IsOpen() without const: a const connection cannot be asked.
struct IsOpenNotConst {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
	bool IsOpen();
};


// Write() has no timeout parameter.
struct WriteWithoutTimeout {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Read() returns the count itself, not a Result.
struct ReadReturnsCount {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	uint32 Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Read() has no timeout parameter.
struct ReadWithoutTimeout {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer);
};


// Write() returns bool.
struct WriteReturnsBool {
	ResultStatus Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	bool Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


// Open() returns bool. Its connection operations are right, so only Transport fails.
struct OpenReturnsBool {
	bool Open(const char* host, uint16 port);
	ResultStatus Close();
	bool IsOpen() const;
	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs);
	Result<uint32> Read(std::span<uint8> buffer, uint32 timeoutMs);
};


}


static_assert(Mqtt::Connection<CompleteTransport>, "a type with every operation is a Connection");
static_assert(Mqtt::Transport<CompleteTransport>, "a type with every operation is a Transport");
static_assert(Mqtt::Connection<FakeTransport>, "FakeTransport is a Connection");
static_assert(Mqtt::Transport<FakeTransport>, "FakeTransport is a Transport");
static_assert(Mqtt::Transport<Mqtt::SocketTransport<SocketAdapter>>, "SocketTransport over SocketAdapter is a Transport");
static_assert(Mqtt::Transport<Mqtt::SocketTransport<ScriptedSocket>>, "SocketTransport over a port's own type is a Transport");

static_assert(!Mqtt::Connection<WithoutWrite>, "a type without Write() is not a Connection");
static_assert(!Mqtt::Connection<WithoutRead>, "a type without Read() is not a Connection");
static_assert(!Mqtt::Connection<WithoutClose>, "a type without Close() is not a Connection");
static_assert(!Mqtt::Connection<WithoutIsOpen>, "a type without IsOpen() is not a Connection");
static_assert(!Mqtt::Connection<IsOpenNotConst>, "IsOpen() must be callable on a const object");
static_assert(!Mqtt::Connection<WriteReturnsBool>, "Write() must return ResultStatus");
static_assert(!Mqtt::Connection<WriteWithoutTimeout>, "Write() must take the timeout");
static_assert(!Mqtt::Connection<WriteWithoutTimeout>, "Write() must take the timeout");
static_assert(!Mqtt::Connection<ReadReturnsCount>, "Read() must return Result<uint32>");
static_assert(!Mqtt::Connection<ReadWithoutTimeout>, "Read() must take the timeout");

static_assert(Mqtt::Connection<WithoutOpen>, "Open() is not part of Connection");
static_assert(!Mqtt::Transport<WithoutOpen>, "a type without Open() is not a Transport");
static_assert(!Mqtt::Transport<OpenReturnsBool>, "Open() must return ResultStatus");


namespace {


// The socket adapter of the test: a SocketTransport over it, with the transport and the adapter in one place.
struct SocketHarness {
	ScriptedSocket socket;
	Mqtt::SocketTransport<SocketAdapter> transport{ socket };
};


// A ScriptedSocket that records the I/O limit in force when each write reaches the socket.
class LimitRecordingSocket : public ScriptedSocket {
public:
	std::vector<uint32> limitsAtWrite;


	ResultStatus WriteByteArray(const uint8* buffer, uint32 size) override {
		limitsAtWrite.push_back(ioTimeoutMs);
		return ScriptedSocket::WriteByteArray(buffer, size);
	}
};


}


TEST_CASE(TransportOpenAndCloseReachTheAdapter) {
	SocketHarness harness;
	CHECK_EQ(harness.transport.Open("broker.example", 8883), ResultStatus::ok);
	CHECK_EQ(harness.socket.lastHost, "broker.example");
	CHECK_EQ(harness.socket.lastPort, 8883);
	CHECK(harness.transport.IsOpen());
	CHECK_EQ(harness.transport.Close(), ResultStatus::ok);
	CHECK(!harness.transport.IsOpen());
	CHECK_EQ(harness.socket.closeCount, 1);
}


TEST_CASE(TransportWriteSendsEveryByte) {
	SocketHarness harness;
	std::array<uint8, 5> payload = { 0x10, 0x00, 0x04, 0x4D, 0x51 };
	CHECK_EQ(harness.transport.Write(payload, 500), ResultStatus::ok);
	CHECK_EQ(harness.socket.written.size(), payload.size());
	CHECK(harness.socket.written == std::vector<uint8>(payload.begin(), payload.end()));
}


TEST_CASE(TransportWriteErrorIsPassedOn) {
	SocketHarness harness;
	harness.socket.failWriteCall = 1;
	std::array<uint8, 2> payload = { 0xC0, 0x00 };
	CHECK_EQ(harness.transport.Write(payload, 500), ResultStatus::writeError);
	CHECK(harness.socket.written.empty());
}


TEST_CASE(TransportWriteSetsItsLimitThenWrites) {
	LimitRecordingSocket socket;
	Mqtt::SocketTransport<LimitRecordingSocket> transport(socket);
	std::array<uint8, 3> payload = { 7, 8, 9 };

	CHECK_EQ(transport.Write(payload, 750), ResultStatus::ok);
	CHECK_EQ(socket.limitsAtWrite.size(), 1);
	CHECK_EQ(socket.limitsAtWrite.front(), 750);
	CHECK_EQ(socket.written.size(), 3);

	CHECK_EQ(transport.Write(payload, 0), ResultStatus::ok);
	CHECK_EQ(socket.limitsAtWrite.back(), 0);
}


TEST_CASE(TransportReadWithZeroTimeoutDoesNotWait) {
	SocketHarness harness;
	std::array<uint8, 8> buffer{};
	const uint32 nowBefore = harness.socket.nowMs;
	Result<uint32> result = harness.transport.Read(buffer, 0);
	CHECK(result.IsOk());
	CHECK_EQ(result.Value(), 0);
	CHECK_EQ(harness.socket.readTimeouts.back(), 0);
	CHECK_EQ(harness.socket.nowMs, nowBefore);
}


TEST_CASE(TransportReadWithTimeoutWaitsForThatLimit) {
	SocketHarness harness;
	std::array<uint8, 8> buffer{};
	const uint32 nowBefore = harness.socket.nowMs;
	Result<uint32> result = harness.transport.Read(buffer, 250);
	CHECK(result.IsOk());
	CHECK_EQ(result.Value(), 0);
	CHECK_EQ(harness.socket.readTimeouts.back(), 250);
	CHECK_EQ(harness.socket.nowMs, nowBefore + 250);
}


TEST_CASE(TransportReadReturnsTheBytesReceived) {
	SocketHarness harness;
	harness.socket.QueueText("abc");
	std::array<uint8, 8> buffer{};
	Result<uint32> result = harness.transport.Read(buffer, 100);
	CHECK(result.IsOk());
	CHECK_EQ(result.Value(), 3);
	CHECK_EQ(buffer[0], 'a');
	CHECK_EQ(buffer[2], 'c');
}


TEST_CASE(TransportTimeoutThenDataInTheNextRead) {
	SocketHarness harness;
	harness.socket.QueueStatus(ResultStatus::timeout);
	harness.socket.QueueText("xy");
	std::array<uint8, 8> buffer{};

	Result<uint32> first = harness.transport.Read(buffer, 100);
	CHECK(first.IsOk());
	CHECK_EQ(first.Value(), 0);

	Result<uint32> second = harness.transport.Read(buffer, 100);
	CHECK(second.IsOk());
	CHECK_EQ(second.Value(), 2);
}


TEST_CASE(TransportClosedPeerGivesNoConnection) {
	SocketHarness harness;
	harness.socket.QueueStatus(ResultStatus::connectionClosed);
	std::array<uint8, 8> buffer{};
	Result<uint32> result = harness.transport.Read(buffer, 100);
	CHECK(result.IsErr());
	CHECK_EQ(result.Error(), ResultStatus::noConnection);
}


TEST_CASE(TransportReadErrorIsPassedOn) {
	SocketHarness harness;
	harness.socket.QueueStatus(ResultStatus::readError);
	std::array<uint8, 8> buffer{};
	Result<uint32> result = harness.transport.Read(buffer, 100);
	CHECK(result.IsErr());
	CHECK_EQ(result.Error(), ResultStatus::readError);
}


TEST_CASE(FakeTransportSplitsChunksAndReportsPeerClose) {
	FakeTransport transport;
	CHECK_EQ(transport.Open("broker.example", 1883), ResultStatus::ok);

	std::array<uint8, 4> first = { 1, 2, 3, 4 };
	transport.Queue(first);
	std::array<uint8, 8> buffer{};

	Result<uint32> part = transport.Read(std::span<uint8>(buffer.data(), 2), 50);
	CHECK(part.IsOk());
	CHECK_EQ(part.Value(), 2);
	CHECK_EQ(buffer[1], 2);

	Result<uint32> rest = transport.Read(buffer, 50);
	CHECK(rest.IsOk());
	CHECK_EQ(rest.Value(), 2);
	CHECK_EQ(buffer[1], 4);

	Result<uint32> quiet = transport.Read(buffer, 50);
	CHECK(quiet.IsOk());
	CHECK_EQ(quiet.Value(), 0);

	transport.CloseFromPeer();
	Result<uint32> closed = transport.Read(buffer, 50);
	CHECK(closed.IsErr());
	CHECK_EQ(closed.Error(), ResultStatus::noConnection);
}


TEST_CASE(FakeTransportRecordsEveryWriteTimeout) {
	FakeTransport transport;
	CHECK_EQ(transport.Open("broker.example", 1883), ResultStatus::ok);
	std::array<uint8, 2> payload = { 0xE0, 0x00 };

	CHECK_EQ(transport.Write(payload, 300), ResultStatus::ok);
	transport.FailWrite(ResultStatus::timeout);
	CHECK_EQ(transport.Write(payload, 0), ResultStatus::timeout);

	CHECK_EQ(transport.writeTimeouts.size(), 2);
	CHECK_EQ(transport.writeTimeouts[0], 300);
	CHECK_EQ(transport.writeTimeouts[1], 0);
	CHECK_EQ(transport.written.size(), 2);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("TestTransport");
}
