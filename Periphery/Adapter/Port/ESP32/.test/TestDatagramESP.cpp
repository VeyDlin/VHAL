#include <VHAL.h>
#include <lwip/sockets.h>
#include <lwip/netdb.h>
#include <esp_netif.h>
#include <esp_idf_version.h>
#include <esp_tls.h>
#include <esp_crt_bundle.h>
#include <sdkconfig.h>
#include <Adapter/Port/ESP32/Common/DatagramAdapterESP.h>
#include <VhalCheck.h>
#include <span>

// Host tests of DatagramAdapterESP against the lwIP stand-ins in shim/. The stand-ins have no network: a send succeeds at
// once, and a receive finds nothing queued, so it reports timeout. The datagram contents are tested on the host port.


namespace {


void ResetStub() {
	socketStubRegistry = {};
	socketCallLog.clear();
	addrinfoLiveCount = 0;
	espTlsLiveCount = 0;
	socketStubPendingAccepts.clear();
}


DatagramAdapter::Parameters BindParameters() {
	DatagramAdapter::Parameters parameters;
	parameters.localPort = 0;
	return parameters;
}


void TestFreshDatagramRefusesIo() {
	ResetStub();
	DatagramAdapterESP adapter;
	Endpoint destination;
	destination.address = Ipv4Address(192, 168, 1, 20);
	destination.port = 5353;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(adapter.SendTo(destination, data), ResultStatus::noConnection);

	uint8 buffer[1] = {};
	VHAL_CHECK_EQ(adapter.ReceiveFrom(std::span<uint8>(buffer, 1)).Error(), ResultStatus::noConnection);
	VHAL_CHECK_EQ(adapter.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.SendTo(destination, data), ResultStatus::noInit);
}


void TestBindGivesLocalPortAndReceiveTimesOut() {
	ResetStub();
	DatagramAdapterESP adapter;
	VHAL_CHECK_EQ(adapter.SetParameters(BindParameters()), ResultStatus::ok);
	VHAL_CHECK(SocketStubIsOpen(3));

	Result<uint16> port = adapter.GetLocalPort();
	VHAL_CHECK(port.IsOk());
	if (port.IsOk()) {
		VHAL_CHECK(port.Value() != 0);
	}

	adapter.SetIoTimeout(0);
	uint8 buffer[8] = {};
	VHAL_CHECK(adapter.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer))).IsErr());
	VHAL_CHECK_EQ(adapter.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer))).Error(), ResultStatus::timeout);
	adapter.Deinitialization();
}


void TestSendToIsSent() {
	ResetStub();
	DatagramAdapterESP adapter;
	VHAL_CHECK_EQ(adapter.SetParameters(BindParameters()), ResultStatus::ok);

	Endpoint destination;
	destination.address = Ipv4Address(192, 168, 1, 20);
	destination.port = 5353;
	const uint8 payload[3] = { 1, 2, 3 };
	VHAL_CHECK_EQ(adapter.SendTo(destination, std::span<const uint8>(payload, 3)), ResultStatus::ok);
	adapter.Deinitialization();
}


// A group must be a multicast address; the join and the leave go to the stack, which accepts them.
void TestMulticastMembership() {
	ResetStub();
	DatagramAdapterESP adapter;
	VHAL_CHECK_EQ(adapter.SetParameters(BindParameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.JoinMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.LeaveMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.JoinMulticast(Ipv4Address(10, 0, 0, 1)), ResultStatus::invalidParameter);
	adapter.Deinitialization();
}


// Deinitialization() closes the socket; every operation then refuses with noInit.
void TestDeinitializationClosesSocket() {
	ResetStub();
	DatagramAdapterESP adapter;
	VHAL_CHECK_EQ(adapter.SetParameters(BindParameters()), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK(!SocketStubIsOpen(3));
	VHAL_CHECK_EQ(adapter.GetLocalPort().Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(adapter.JoinMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::noInit);
}


// With the stack not started no socket is created.
void TestStackNotStartedRefusesBinding() {
	ResetStub();
	socketStubRegistry.stackStarted = false;
	DatagramAdapterESP adapter;
	VHAL_CHECK_EQ(adapter.SetParameters(BindParameters()), ResultStatus::noInit);
	VHAL_CHECK(!SocketStubIsOpen(3));
	socketStubRegistry.stackStarted = true;
}


}


int main() {
	TestFreshDatagramRefusesIo();
	TestBindGivesLocalPortAndReceiveTimesOut();
	TestSendToIsSent();
	TestMulticastMembership();
	TestDeinitializationClosesSocket();
	TestStackNotStartedRefusesBinding();
	return VhalCheck::Finish("TestDatagramESP");
}
