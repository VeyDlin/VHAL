#include <VHAL.h>
#include <Adapter/Port/Host/SocketListenerAdapterHost.h>
#include <VhalCheck.h>
#include <chrono>
#include <cstdio>

// Host tests of SocketListenerAdapter over the host port, on 127.0.0.1. One thread runs both ends: a client's connect()
// completes in the kernel's backlog before accept() is called, so the test opens a client first and accepts it after.


namespace {


ResultStatus StatusOf(const Result<SocketAdapter *>& result) {
	return result.IsErr() ? result.Error() : ResultStatus::ok;
}


// Binds a free port on 127.0.0.1 and returns it. The backlog is large enough for every client a test opens.
uint16 ListenFree(SocketListenerAdapterHost<2>& listener) {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = 0;
	parameters.backlog = 8;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	listener.SetAcceptTimeout(2000);

	Result<uint16> port = listener.GetLocalPort();
	VHAL_CHECK(port.IsOk());
	return port.IsOk() ? port.Value() : static_cast<uint16>(0);
}


void ConnectClient(SocketAdapterHost& client, uint16 port) {
	VHAL_CHECK_EQ(client.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Open("127.0.0.1", port), ResultStatus::ok);
	client.SetIoTimeout(2000);
}


// Accepts one connection and sets its I/O timeout, so a read that never comes fails the test instead of hanging it.
SocketAdapter *AcceptOne(SocketListenerAdapterHost<2>& listener) {
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	if (accepted.IsErr()) {
		return nullptr;
	}

	accepted.Value()->SetIoTimeout(2000);
	return accepted.Value();
}


void TestPortZeroGivesRealPort() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);
	VHAL_CHECK(port != 0);
}


void TestConnectAcceptAndExchangeData() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);

	SocketAdapterHost client;
	ConnectClient(client, port);

	SocketAdapter *connection = AcceptOne(listener);
	VHAL_CHECK(connection != nullptr);
	if (connection == nullptr) {
		return;
	}

	VHAL_CHECK(connection->IsOpen());

	// An accepted connection is not opened again: Open() says so with invalidParameter.
	VHAL_CHECK_EQ(connection->Open("127.0.0.1", port), ResultStatus::invalidParameter);
	VHAL_CHECK(connection->IsOpen());

	VHAL_CHECK_EQ(client.WriteString("ping"), ResultStatus::ok);
	uint8 buffer[16] = {};
	Result<uint32> received = connection->ReadByteArray(buffer, sizeof(buffer));
	VHAL_CHECK(received.IsOk());
	if (received.IsOk()) {
		VHAL_CHECK_EQ(received.Value(), 4U);
		VHAL_CHECK(buffer[0] == 'p' && buffer[3] == 'g');
	}

	VHAL_CHECK_EQ(connection->WriteString("pong"), ResultStatus::ok);
	received = client.ReadByteArray(buffer, sizeof(buffer));
	VHAL_CHECK(received.IsOk());
	if (received.IsOk()) {
		VHAL_CHECK_EQ(received.Value(), 4U);
	}

	// The client sees the listener's port as its peer; the accepted connection sees the client's address.
	Result<Endpoint> clientPeer = client.GetPeer();
	VHAL_CHECK(clientPeer.IsOk());
	if (clientPeer.IsOk()) {
		VHAL_CHECK(clientPeer.Value().address == Ipv4Address(127, 0, 0, 1));
		VHAL_CHECK_EQ(clientPeer.Value().port, port);
	}

	Result<Endpoint> acceptedPeer = connection->GetPeer();
	VHAL_CHECK(acceptedPeer.IsOk());
	if (acceptedPeer.IsOk()) {
		VHAL_CHECK(acceptedPeer.Value().address == Ipv4Address(127, 0, 0, 1));
		VHAL_CHECK(acceptedPeer.Value().port != 0);
	}

	connection->Close();
	client.Close();
	listener.Deinitialization();
}


void TestClientCloseGivesConnectionClosed() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);

	SocketAdapterHost client;
	ConnectClient(client, port);

	SocketAdapter *connection = AcceptOne(listener);
	VHAL_CHECK(connection != nullptr);
	if (connection == nullptr) {
		return;
	}

	VHAL_CHECK_EQ(client.Close(), ResultStatus::ok);
	uint8 buffer[4] = {};
	Result<uint32> received = connection->ReadByteArray(buffer, sizeof(buffer));
	VHAL_CHECK(received.IsErr());
	if (received.IsErr()) {
		VHAL_CHECK_EQ(received.Error(), ResultStatus::connectionClosed);
	}

	connection->Close();
	listener.Deinitialization();
}


void TestNonBlockingAcceptWithNothingPendingTimesOut() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);
	(void)port;

	listener.SetAcceptTimeout(0);
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	Result<SocketAdapter *> accepted = listener.Accept();
	std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();

	VHAL_CHECK(accepted.IsErr());
	if (accepted.IsErr()) {
		VHAL_CHECK_EQ(accepted.Error(), ResultStatus::timeout);
	}

	VHAL_CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(finished - started).count() < 1000);
	listener.Deinitialization();
}


// With two slots and a third pending client, Accept() gives busy and leaves the third connection queued. Closing one
// slot frees it, and the next Accept() takes the queued connection: the tag byte the third client sent proves it.
void TestPoolFullGivesBusyThenSlotIsReused() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);

	SocketAdapterHost first;
	SocketAdapterHost second;
	SocketAdapterHost third;
	ConnectClient(first, port);
	ConnectClient(second, port);
	ConnectClient(third, port);
	VHAL_CHECK_EQ(first.WriteByteArray(reinterpret_cast<const uint8 *>("A"), 1), ResultStatus::ok);
	VHAL_CHECK_EQ(second.WriteByteArray(reinterpret_cast<const uint8 *>("B"), 1), ResultStatus::ok);
	VHAL_CHECK_EQ(third.WriteByteArray(reinterpret_cast<const uint8 *>("C"), 1), ResultStatus::ok);

	SocketAdapter *slotA = AcceptOne(listener);
	SocketAdapter *slotB = AcceptOne(listener);
	VHAL_CHECK(slotA != nullptr && slotB != nullptr);
	if (slotA == nullptr || slotB == nullptr) {
		return;
	}

	VHAL_CHECK_EQ(StatusOf(listener.Accept()), ResultStatus::busy);

	VHAL_CHECK_EQ(slotA->Close(), ResultStatus::ok);
	SocketAdapter *slotC = AcceptOne(listener);
	VHAL_CHECK(slotC != nullptr);
	if (slotC == nullptr) {
		return;
	}

	uint8 tag = 0;
	Result<uint32> received = slotC->ReadByteArray(&tag, 1);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(tag == 'C');

	slotB->Close();
	slotC->Close();
	first.Close();
	second.Close();
	third.Close();
	listener.Deinitialization();
}


// A slot that is used again gives a connection that starts with the default I/O timeout and the default parameters, not with those of the
// connection before it. The pool has one slot, so the second accept must take the same slot.
void TestReusedSlotStartsWithDefaultIoTimeout() {
	SocketListenerAdapterHost<1> listener;
	SocketListenerAdapter::Parameters parameters;
	parameters.port = 0;
	parameters.backlog = 8;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	listener.SetAcceptTimeout(2000);
	Result<uint16> port = listener.GetLocalPort();
	VHAL_CHECK(port.IsOk());
	if (port.IsErr()) {
		return;
	}

	SocketAdapterHost first;
	ConnectClient(first, port.Value());
	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	if (accepted.IsErr()) {
		return;
	}

	SocketAdapter::Parameters changed;
	changed.connectTimeoutMs = 777U;
	VHAL_CHECK_EQ(accepted.Value()->SetParameters(changed), ResultStatus::ok);
	accepted.Value()->SetIoTimeout(0U);
	VHAL_CHECK_EQ(accepted.Value()->Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(first.Close(), ResultStatus::ok);

	SocketAdapterHost second;
	ConnectClient(second, port.Value());
	Result<SocketAdapter *> reused = listener.Accept();
	VHAL_CHECK(reused.IsOk());
	if (reused.IsOk()) {
		VHAL_CHECK(reused.Value() == accepted.Value());
		VHAL_CHECK_EQ(reused.Value()->GetIoTimeout(), SocketAdapter::DefaultIoTimeoutMs);
		VHAL_CHECK_EQ(reused.Value()->GetParameters().connectTimeoutMs, SocketAdapter::Parameters().connectTimeoutMs);
		VHAL_CHECK_EQ(reused.Value()->Close(), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(second.Close(), ResultStatus::ok);
	listener.Deinitialization();
}


// Closing the listener stops accepting and keeps the accepted connection working.
void TestListenerCloseKeepsAcceptedConnections() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);

	SocketAdapterHost client;
	ConnectClient(client, port);
	SocketAdapter *connection = AcceptOne(listener);
	VHAL_CHECK(connection != nullptr);
	if (connection == nullptr) {
		return;
	}

	VHAL_CHECK_EQ(listener.Close(), ResultStatus::ok);
	VHAL_CHECK_EQ(StatusOf(listener.Accept()), ResultStatus::noConnection);
	Result<uint16> closedPort = listener.GetLocalPort();
	VHAL_CHECK(closedPort.IsErr());
	if (closedPort.IsErr()) {
		VHAL_CHECK_EQ(closedPort.Error(), ResultStatus::noConnection);
	}

	VHAL_CHECK_EQ(client.WriteString("x"), ResultStatus::ok);
	uint8 tag = 0;
	Result<uint32> received = connection->ReadByteArray(&tag, 1);
	VHAL_CHECK(received.IsOk());
	VHAL_CHECK(tag == 'x');

	connection->Close();
	client.Close();
	listener.Deinitialization();
}


// Deinitialization() closes the listener and every pooled connection. The clients see the connections end, and the
// listener and the connections refuse with noInit until the next SetParameters().
void TestDeinitializationClosesEverything() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);

	SocketAdapterHost first;
	SocketAdapterHost second;
	ConnectClient(first, port);
	ConnectClient(second, port);
	SocketAdapter *slotA = AcceptOne(listener);
	SocketAdapter *slotB = AcceptOne(listener);
	VHAL_CHECK(slotA != nullptr && slotB != nullptr);
	if (slotA == nullptr || slotB == nullptr) {
		return;
	}

	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK(!slotA->IsOpen());
	VHAL_CHECK(!slotB->IsOpen());

	uint8 buffer[4] = {};
	Result<uint32> refused = slotA->ReadByteArray(buffer, sizeof(buffer));
	VHAL_CHECK(refused.IsErr());
	if (refused.IsErr()) {
		VHAL_CHECK_EQ(refused.Error(), ResultStatus::noInit);
	}

	Result<uint32> seenByClient = first.ReadByteArray(buffer, sizeof(buffer));
	VHAL_CHECK(seenByClient.IsErr());
	if (seenByClient.IsErr()) {
		VHAL_CHECK_EQ(seenByClient.Error(), ResultStatus::connectionClosed);
	}

	VHAL_CHECK_EQ(StatusOf(listener.Accept()), ResultStatus::noInit);
	VHAL_CHECK(listener.GetLocalPort().IsErr());
	VHAL_CHECK_EQ(listener.GetLocalPort().Error(), ResultStatus::noInit);

	first.Close();
	second.Close();
}


// The deinitialized state refuses every operation of the listener, and SetParameters() brings it back.
void TestDeinitializedListenerRefuses() {
	SocketListenerAdapterHost<2> listener;
	uint16 port = ListenFree(listener);
	(void)port;

	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK_EQ(StatusOf(listener.Accept()), ResultStatus::noInit);
	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);

	SocketListenerAdapter::Parameters parameters;
	VHAL_CHECK_EQ(listener.SetParameters(parameters), ResultStatus::ok);
	VHAL_CHECK(listener.GetLocalPort().IsOk());
	listener.Deinitialization();
}


// The client socket refuses the same way once it is deinitialized, and its peer is unknown until it connects.
void TestDeinitializedClientRefuses() {
	SocketAdapterHost client;
	VHAL_CHECK(client.GetPeer().IsErr());
	VHAL_CHECK_EQ(client.GetPeer().Error(), ResultStatus::noConnection);

	VHAL_CHECK_EQ(client.SetParameters(SocketAdapter::Parameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Open("127.0.0.1", 9), ResultStatus::noInit);
	VHAL_CHECK(client.Resolve("127.0.0.1").IsErr());
	VHAL_CHECK_EQ(client.Resolve("127.0.0.1").Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(client.WriteString("x"), ResultStatus::noInit);
	uint8 buffer[1] = {};
	VHAL_CHECK_EQ(client.ReadByteArray(buffer, 1).Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(client.GetPeer().Error(), ResultStatus::noInit);
}


}


int main() {
	TestPortZeroGivesRealPort();
	TestConnectAcceptAndExchangeData();
	TestClientCloseGivesConnectionClosed();
	TestNonBlockingAcceptWithNothingPendingTimesOut();
	TestPoolFullGivesBusyThenSlotIsReused();
	TestReusedSlotStartsWithDefaultIoTimeout();
	TestListenerCloseKeepsAcceptedConnections();
	TestDeinitializationClosesEverything();
	TestDeinitializedListenerRefuses();
	TestDeinitializedClientRefuses();
	return VhalCheck::Finish("TestSocketListenerHost");
}
