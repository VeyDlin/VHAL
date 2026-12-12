// The listener concept and the two listeners that satisfy it. The concept checks are static_asserts: a type that misses ConnectionType,
// a ConnectionType that is not a Connection, or a member with the wrong signature must not satisfy Listener. SocketListener runs over a
// fake SocketListenerAdapter whose pool holds ScriptedSockets, and the checks cover the accept timeout set before each Accept(), the
// read and write through the pooled socket, the passing on of timeout, busy and noConnection, and the Close() that frees the slot.
// FakeListener is checked on its own: the connections it hands out, its scripted failures and its close.
#include "FakeListener.h"
#include "FakeTransport.h"
#include "ScriptedSocket.h"
#include <Adapter/SocketAdapter.h>
#include <Adapter/SocketListenerAdapter.h>
#include <Protocols/Network/Mqtt/Listener.h>
#include <Protocols/Network/Mqtt/SocketListener.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <TestRunner.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>
#include <vector>


namespace {


// The listener adapter of the test. Its pool holds kPoolSize ScriptedSockets. Offer() makes one connection pending. Accept() returns
// busy when every pool socket is open (the pending connection waits), timeout when nothing is pending, and otherwise opens a free pool
// socket and returns it. Close() of the listener makes Accept() return noConnection. The accept timeout in force at each Accept() is
// kept in timeoutsAtAccept, so a test sees whether SocketListener set it first.
class FakeSocketListenerAdapter : public SocketListenerAdapter {
public:
	static constexpr std::size_t kPoolSize = 2U;

	std::array<ScriptedSocket, kPoolSize> pool;
	std::vector<uint32> timeoutsAtAccept;
	int listenerCloseCount = 0;

private:
	uint32 pendingCount = 0U;
	bool listening = true;


public:
	void Offer() {
		pendingCount++;
	}


	Result<SocketAdapter*> Accept() override {
		timeoutsAtAccept.push_back(acceptTimeout);
		if (!listening) {
			return ResultStatus::noConnection;
		}

		ScriptedSocket* slot = FindFreeSlot();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		if (pendingCount == 0U) {
			return ResultStatus::timeout;
		}

		pendingCount--;
		slot->Open("client.example", 0);
		return static_cast<SocketAdapter*>(slot);
	}


	Result<uint16> GetLocalPort() override {
		return static_cast<uint16>(0U);
	}


	ResultStatus Close() override {
		listenerCloseCount++;
		listening = false;
		return ResultStatus::ok;
	}


protected:
	ResultStatus Initialization() override {
		return ResultStatus::ok;
	}


private:
	ScriptedSocket* FindFreeSlot() {
		for (ScriptedSocket& socket : pool) {
			if (!socket.IsOpen()) {
				return &socket;
			}
		}

		return nullptr;
	}
};


// A type that is not a connection: it has no operation of Connection.
struct NotAConnection {
};


// No ConnectionType at all.
struct MissingConnectionType {
	Result<FakeListenerConnection> Accept(uint32 timeoutMs);
	ResultStatus Close();
};


// ConnectionType is a type that is not a Connection.
struct ConnectionTypeNotAConnection {
	using ConnectionType = NotAConnection;

	Result<ConnectionType> Accept(uint32 timeoutMs);
	ResultStatus Close();
};


// Accept() has no timeout parameter.
struct AcceptWithoutTimeout {
	using ConnectionType = FakeListenerConnection;

	Result<ConnectionType> Accept();
	ResultStatus Close();
};


// Accept() returns ResultStatus, not a Result of the connection.
struct AcceptReturnsStatus {
	using ConnectionType = FakeListenerConnection;

	ResultStatus Accept(uint32 timeoutMs);
	ResultStatus Close();
};


// Accept() returns a Result of another type than ConnectionType.
struct AcceptReturnsOtherConnection {
	using ConnectionType = FakeListenerConnection;

	Result<FakeTransport> Accept(uint32 timeoutMs);
	ResultStatus Close();
};


// No Close().
struct WithoutClose {
	using ConnectionType = FakeListenerConnection;

	Result<ConnectionType> Accept(uint32 timeoutMs);
};


// Close() returns bool, not ResultStatus.
struct CloseReturnsBool {
	using ConnectionType = FakeListenerConnection;

	Result<ConnectionType> Accept(uint32 timeoutMs);
	bool Close();
};


}


static_assert(Mqtt::Listener<FakeListener<>>, "FakeListener must satisfy Mqtt::Listener");
static_assert(Mqtt::Listener<Mqtt::SocketListener<>>, "SocketListener<> must satisfy Mqtt::Listener");
static_assert(Mqtt::Listener<Mqtt::SocketListener<FakeSocketListenerAdapter, ScriptedSocket>>,
	"SocketListener over a port's own socket type must satisfy Mqtt::Listener");
static_assert(Mqtt::Connection<Mqtt::SocketListener<>::ConnectionType>, "a SocketListener connection must be a Connection");

static_assert(!Mqtt::Listener<MissingConnectionType>, "a type without ConnectionType is not a Listener");
static_assert(!Mqtt::Listener<ConnectionTypeNotAConnection>, "a ConnectionType that is not a Connection is not a Listener");
static_assert(!Mqtt::Listener<AcceptWithoutTimeout>, "Accept() must take the timeout");
static_assert(!Mqtt::Listener<AcceptReturnsStatus>, "Accept() must return Result<ConnectionType>");
static_assert(!Mqtt::Listener<AcceptReturnsOtherConnection>, "Accept() must return Result<ConnectionType>, not another type");
static_assert(!Mqtt::Listener<WithoutClose>, "a type without Close() is not a Listener");
static_assert(!Mqtt::Listener<CloseReturnsBool>, "Close() must return ResultStatus");


TEST_CASE(SocketListenerSetsTheAcceptTimeoutBeforeEachAccept) {
	FakeSocketListenerAdapter adapter;
	Mqtt::SocketListener<FakeSocketListenerAdapter, ScriptedSocket> listener(adapter);
	adapter.Offer();
	adapter.Offer();

	CHECK(listener.Accept(250).IsOk());
	CHECK(listener.Accept(0).IsOk());
	CHECK_EQ(adapter.timeoutsAtAccept.size(), 2);
	CHECK_EQ(adapter.timeoutsAtAccept[0], 250);
	CHECK_EQ(adapter.timeoutsAtAccept[1], 0);
}


TEST_CASE(SocketListenerConnectionReadsAndWritesThroughThePooledSocket) {
	using Listener = Mqtt::SocketListener<FakeSocketListenerAdapter, ScriptedSocket>;
	using Connection = Listener::ConnectionType;

	FakeSocketListenerAdapter adapter;
	Listener listener(adapter);
	adapter.Offer();
	adapter.pool[0].QueueText("ping");

	Result<Connection> accepted = listener.Accept(100);
	CHECK(accepted.IsOk());
	CHECK(accepted.Value().IsOpen());

	std::array<uint8, 8> buffer{};
	Result<uint32> read = accepted.Value().Read(buffer, 120);
	CHECK(read.IsOk());
	CHECK_EQ(read.Value(), 4);
	CHECK_EQ(buffer[0], 'p');
	CHECK_EQ(adapter.pool[0].ioTimeoutMs, 120);

	std::array<uint8, 2> payload = { 0x30, 0x02 };
	CHECK_EQ(accepted.Value().Write(payload, 200), ResultStatus::ok);
	CHECK(adapter.pool[0].written == std::vector<uint8>(payload.begin(), payload.end()));
	CHECK_EQ(adapter.pool[0].ioTimeoutMs, 200);
}


TEST_CASE(SocketListenerWithTheBaseSocketAdapterWritesThroughToThePool) {
	using Listener = Mqtt::SocketListener<FakeSocketListenerAdapter>;

	FakeSocketListenerAdapter adapter;
	Listener listener(adapter);
	adapter.Offer();

	Result<Listener::ConnectionType> accepted = listener.Accept(100);
	CHECK(accepted.IsOk());
	std::array<uint8, 3> payload = { 7, 8, 9 };
	CHECK_EQ(accepted.Value().Write(payload, 100), ResultStatus::ok);
	CHECK_EQ(adapter.pool[0].written.size(), 3);
}


TEST_CASE(SocketListenerPassesOnTimeoutBusyAndNoConnection) {
	using Listener = Mqtt::SocketListener<FakeSocketListenerAdapter, ScriptedSocket>;

	FakeSocketListenerAdapter adapter;
	Listener listener(adapter);

	Result<Listener::ConnectionType> nothing = listener.Accept(0);
	CHECK(nothing.IsErr());
	CHECK_EQ(nothing.Error(), ResultStatus::timeout);

	adapter.Offer();
	adapter.Offer();
	adapter.Offer();
	Result<Listener::ConnectionType> first = listener.Accept(0);
	Result<Listener::ConnectionType> second = listener.Accept(0);
	CHECK(first.IsOk());
	CHECK(second.IsOk());

	Result<Listener::ConnectionType> full = listener.Accept(0);
	CHECK(full.IsErr());
	CHECK_EQ(full.Error(), ResultStatus::busy);

	CHECK_EQ(first.Value().Close(), ResultStatus::ok);
	Result<Listener::ConnectionType> reused = listener.Accept(0);
	CHECK(reused.IsOk());

	CHECK_EQ(listener.Close(), ResultStatus::ok);
	CHECK_EQ(adapter.listenerCloseCount, 1);
	Result<Listener::ConnectionType> closed = listener.Accept(0);
	CHECK(closed.IsErr());
	CHECK_EQ(closed.Error(), ResultStatus::noConnection);
}


TEST_CASE(SocketListenerConnectionCloseReachesThePooledSocketClose) {
	using Listener = Mqtt::SocketListener<FakeSocketListenerAdapter, ScriptedSocket>;

	FakeSocketListenerAdapter adapter;
	Listener listener(adapter);
	adapter.Offer();

	Result<Listener::ConnectionType> accepted = listener.Accept(100);
	CHECK(accepted.IsOk());
	CHECK(adapter.pool[0].IsOpen());
	CHECK_EQ(accepted.Value().Close(), ResultStatus::ok);
	CHECK(!accepted.Value().IsOpen());
	CHECK_EQ(adapter.pool[0].closeCount, 1);
	CHECK(!adapter.pool[0].IsOpen());
}


TEST_CASE(FakeListenerHandsOutOfferedConnectionsInOrder) {
	FakeListener<> listener;
	std::array<uint8, 2> incoming = { 'a', 'b' };
	listener.connections[0].Queue(incoming);
	listener.Offer();

	Result<FakeListener<>::ConnectionType> first = listener.Accept(300);
	CHECK(first.IsOk());
	CHECK(first.Value().IsOpen());
	CHECK_EQ(listener.connections[0].openCount, 1);
	CHECK_EQ(listener.acceptTimeouts.back(), 300);

	std::array<uint8, 8> buffer{};
	Result<uint32> read = first.Value().Read(buffer, 50);
	CHECK(read.IsOk());
	CHECK_EQ(read.Value(), 2);
	CHECK_EQ(buffer[1], 'b');

	std::array<uint8, 1> payload = { 0x20 };
	CHECK_EQ(first.Value().Write(payload, 75), ResultStatus::ok);
	CHECK_EQ(listener.connections[0].written.size(), 1);
	CHECK_EQ(listener.connections[0].writeTimeouts.back(), 75);

	Result<FakeListener<>::ConnectionType> none = listener.Accept(0);
	CHECK(none.IsErr());
	CHECK_EQ(none.Error(), ResultStatus::timeout);

	CHECK_EQ(first.Value().Close(), ResultStatus::ok);
	CHECK_EQ(listener.connections[0].closeCount, 1);
	CHECK(!listener.connections[0].IsOpen());
}


TEST_CASE(FakeListenerScriptedFailureAppliesToOneAccept) {
	FakeListener<> listener;
	listener.Offer();

	listener.FailAccept(ResultStatus::busy);
	Result<FakeListener<>::ConnectionType> refused = listener.Accept(0);
	CHECK(refused.IsErr());
	CHECK_EQ(refused.Error(), ResultStatus::busy);

	listener.FailAccept(ResultStatus::timeout);
	Result<FakeListener<>::ConnectionType> late = listener.Accept(0);
	CHECK(late.IsErr());
	CHECK_EQ(late.Error(), ResultStatus::timeout);

	Result<FakeListener<>::ConnectionType> accepted = listener.Accept(0);
	CHECK(accepted.IsOk());
	CHECK_EQ(listener.acceptTimeouts.size(), 3);
}


TEST_CASE(FakeListenerCloseMakesAcceptNoConnection) {
	FakeListener<> listener;
	listener.Offer();

	CHECK_EQ(listener.Close(), ResultStatus::ok);
	CHECK_EQ(listener.closeCount, 1);

	Result<FakeListener<>::ConnectionType> refused = listener.Accept(0);
	CHECK(refused.IsErr());
	CHECK_EQ(refused.Error(), ResultStatus::noConnection);
	CHECK_EQ(listener.connections[0].openCount, 0);
}


int main() {
	TestRunner::RunAll();
	return VhalCheck::Finish("TestListener");
}
