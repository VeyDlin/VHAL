#include <VHAL.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <esp_netif.h>
#include <esp_idf_version.h>
#include <esp_tls.h>
#include <esp_crt_bundle.h>
#include <sdkconfig.h>
#include <Adapter/Port/ESP32/Common/SocketListenerAdapterESP.h>
#include <VhalCheck.h>

// Host tests of SocketListenerAdapterESP against the lwIP stand-ins in shim/. The stand-ins have no network, so a test
// makes a connection pending by pushing a descriptor onto socketStubPendingAccepts, and lwip_accept() hands it out. With
// nothing pending lwip_accept() fails with EWOULDBLOCK, which the listener reports as timeout.


namespace {


void ResetStub() {
	socketStubRegistry = {};
	socketCallLog.clear();
	addrinfoLiveCount = 0;
	espTlsLiveCount = 0;
	socketStubPendingAccepts.clear();
}


SocketListenerAdapter::Parameters ListenParameters() {
	SocketListenerAdapter::Parameters parameters;
	parameters.port = 0;
	parameters.backlog = 2;
	return parameters;
}


void TestFreshListenerRefusesAccept() {
	ResetStub();
	SocketListenerAdapterESP<2> listener;
	VHAL_CHECK(listener.Accept().IsErr());
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::noConnection);

	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::noInit);
}


void TestListenBindsAndAcceptTimesOut() {
	ResetStub();
	SocketListenerAdapterESP<2> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	VHAL_CHECK(SocketStubIsOpen(3));

	Result<uint16> port = listener.GetLocalPort();
	VHAL_CHECK(port.IsOk());
	if (port.IsOk()) {
		VHAL_CHECK(port.Value() != 0);
	}

	listener.SetAcceptTimeout(0);
	VHAL_CHECK(listener.Accept().IsErr());
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::timeout);
	listener.Deinitialization();
}


// A pending connection is accepted into a slot. It is open and initialized, its Open() refuses, and its peer is reported.
void TestAcceptedConnectionIsOpenAndRefusesOpen() {
	ResetStub();
	SocketListenerAdapterESP<2> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	socketStubPendingAccepts.push_back(SocketStubOpen());

	Result<SocketAdapter *> accepted = listener.Accept();
	VHAL_CHECK(accepted.IsOk());
	if (accepted.IsErr()) {
		return;
	}

	SocketAdapter *connection = accepted.Value();
	VHAL_CHECK(connection->IsOpen());
	VHAL_CHECK_EQ(connection->Open("example.test", 80), ResultStatus::invalidParameter);
	VHAL_CHECK(connection->IsOpen());
	VHAL_CHECK(connection->GetPeer().IsOk());
	listener.Deinitialization();
}


// A slot that is used again gives a connection that starts with the default I/O timeout and the default parameters, not with those of the
// connection before it.
void TestReusedSlotStartsWithDefaultIoTimeout() {
	ResetStub();
	SocketListenerAdapterESP<1> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	socketStubPendingAccepts.push_back(SocketStubOpen());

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
	socketStubPendingAccepts.push_back(SocketStubOpen());

	Result<SocketAdapter *> reused = listener.Accept();
	VHAL_CHECK(reused.IsOk());
	if (reused.IsOk()) {
		VHAL_CHECK(reused.Value() == accepted.Value());
		VHAL_CHECK_EQ(reused.Value()->GetIoTimeout(), SocketAdapter::DefaultIoTimeoutMs);
		VHAL_CHECK_EQ(reused.Value()->GetParameters().connectTimeoutMs, SocketAdapter::Parameters().connectTimeoutMs);
	}

	listener.Deinitialization();
}


// With one slot, a second pending connection gives busy and stays queued. Closing the slot frees it for that connection.
void TestFullPoolGivesBusyAndLeavesPendingQueued() {
	ResetStub();
	SocketListenerAdapterESP<1> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	socketStubPendingAccepts.push_back(SocketStubOpen());
	socketStubPendingAccepts.push_back(SocketStubOpen());

	Result<SocketAdapter *> first = listener.Accept();
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(listener.Accept().IsErr());
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::busy);
	VHAL_CHECK_EQ(socketStubPendingAccepts.size(), 1U);

	if (first.IsOk()) {
		VHAL_CHECK_EQ(first.Value()->Close(), ResultStatus::ok);
	}

	VHAL_CHECK(listener.Accept().IsOk());
	VHAL_CHECK(socketStubPendingAccepts.empty());
	listener.Deinitialization();
}


// Deinitialization() closes the listener and every pooled connection, and the adapters refuse with noInit afterwards.
void TestDeinitializationClosesListenerAndConnections() {
	ResetStub();
	SocketListenerAdapterESP<2> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::ok);
	socketStubPendingAccepts.push_back(SocketStubOpen());
	socketStubPendingAccepts.push_back(SocketStubOpen());

	Result<SocketAdapter *> first = listener.Accept();
	Result<SocketAdapter *> second = listener.Accept();
	VHAL_CHECK(first.IsOk() && second.IsOk());
	if (first.IsErr() || second.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(listener.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK(!SocketStubIsOpen(3));
	VHAL_CHECK(!first.Value()->IsOpen());
	VHAL_CHECK(!second.Value()->IsOpen());
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(listener.GetLocalPort().Error(), ResultStatus::noInit);
}


// With the TCP/IP stack not started, no lwIP call is made: SetParameters() refuses and the listener is not listening.
void TestStackNotStartedRefusesBinding() {
	ResetStub();
	socketStubRegistry.stackStarted = false;
	SocketListenerAdapterESP<2> listener;
	VHAL_CHECK_EQ(listener.SetParameters(ListenParameters()), ResultStatus::noInit);
	VHAL_CHECK(!SocketStubIsOpen(3));
	VHAL_CHECK_EQ(listener.Accept().Error(), ResultStatus::noConnection);
	socketStubRegistry.stackStarted = true;
}


}


int main() {
	TestFreshListenerRefusesAccept();
	TestListenBindsAndAcceptTimesOut();
	TestAcceptedConnectionIsOpenAndRefusesOpen();
	TestReusedSlotStartsWithDefaultIoTimeout();
	TestFullPoolGivesBusyAndLeavesPendingQueued();
	TestDeinitializationClosesListenerAndConnections();
	TestStackNotStartedRefusesBinding();
	return VhalCheck::Finish("TestSocketListenerESP");
}
