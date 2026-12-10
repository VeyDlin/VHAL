#include <VHAL.h>
#include <Adapter/Port/Host/DatagramAdapterHost.h>
#include <VhalCheck.h>
#include <chrono>
#include <cstdio>
#include <span>

// Host tests of DatagramAdapter over the host port, on 127.0.0.1. One thread sends and receives: the datagrams queue in
// the kernel until the receiver reads them.


namespace {


// Binds a free port on 127.0.0.1 and returns it.
uint16 BindFree(DatagramAdapterHost& adapter) {
	DatagramAdapter::Parameters parameters;
	parameters.localPort = 0;
	VHAL_CHECK_EQ(adapter.SetParameters(parameters), ResultStatus::ok);
	adapter.SetIoTimeout(2000);

	Result<uint16> port = adapter.GetLocalPort();
	VHAL_CHECK(port.IsOk());
	return port.IsOk() ? port.Value() : static_cast<uint16>(0);
}


void TestPortZeroGivesRealPort() {
	DatagramAdapterHost adapter;
	VHAL_CHECK(BindFree(adapter) != 0);
	adapter.Deinitialization();
}


// A datagram goes from one socket to the other on loopback; the receiver reports the sender's endpoint.
void TestSendAndReceiveReportTheSender() {
	DatagramAdapterHost sender;
	DatagramAdapterHost receiver;
	uint16 senderPort = BindFree(sender);
	uint16 receiverPort = BindFree(receiver);

	const char payload[] = "hello";
	std::span<const uint8> data(reinterpret_cast<const uint8 *>(payload), 5);
	Endpoint destination;
	destination.address = Ipv4Address(127, 0, 0, 1);
	destination.port = receiverPort;
	VHAL_CHECK_EQ(sender.SendTo(destination, data), ResultStatus::ok);

	uint8 buffer[16] = {};
	Result<DatagramAdapter::Datagram> received = receiver.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer)));
	VHAL_CHECK(received.IsOk());
	if (received.IsOk()) {
		VHAL_CHECK_EQ(received.Value().size, 5U);
		VHAL_CHECK(!received.Value().truncated);
		VHAL_CHECK(received.Value().from.address == Ipv4Address(127, 0, 0, 1));
		VHAL_CHECK_EQ(received.Value().from.port, senderPort);
	}

	VHAL_CHECK(buffer[0] == 'h' && buffer[4] == 'o');

	sender.Deinitialization();
	receiver.Deinitialization();
}


// A datagram larger than the buffer is cut to the buffer size, and the report says so.
void TestTruncationIsReported() {
	DatagramAdapterHost sender;
	DatagramAdapterHost receiver;
	BindFree(sender);
	uint16 receiverPort = BindFree(receiver);

	const char payload[] = "12345678";
	std::span<const uint8> data(reinterpret_cast<const uint8 *>(payload), 8);
	Endpoint destination;
	destination.address = Ipv4Address(127, 0, 0, 1);
	destination.port = receiverPort;
	VHAL_CHECK_EQ(sender.SendTo(destination, data), ResultStatus::ok);

	uint8 buffer[4] = {};
	Result<DatagramAdapter::Datagram> received = receiver.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer)));
	VHAL_CHECK(received.IsOk());
	if (received.IsOk()) {
		VHAL_CHECK_EQ(received.Value().size, 4U);
		VHAL_CHECK(received.Value().truncated);
	}

	VHAL_CHECK(buffer[0] == '1' && buffer[3] == '4');

	sender.Deinitialization();
	receiver.Deinitialization();
}


// With no timeout, a receive that finds nothing queued returns at once with timeout.
void TestNonBlockingReceiveTimesOut() {
	DatagramAdapterHost receiver;
	BindFree(receiver);
	receiver.SetIoTimeout(0);

	uint8 buffer[8] = {};
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	Result<DatagramAdapter::Datagram> received = receiver.ReceiveFrom(std::span<uint8>(buffer, sizeof(buffer)));
	std::chrono::steady_clock::time_point finished = std::chrono::steady_clock::now();

	VHAL_CHECK(received.IsErr());
	if (received.IsErr()) {
		VHAL_CHECK_EQ(received.Error(), ResultStatus::timeout);
	}

	VHAL_CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(finished - started).count() < 1000);
	receiver.Deinitialization();
}


// A join to 224.0.0.251 (mDNS) either succeeds or fails cleanly, depending on the network, and a successful join is left
// again. A unicast address is refused before the stack sees it. Delivery is not tested: it depends on the network, and CI
// containers often have none.
void TestMulticastJoinIsOkOrCleanError() {
	DatagramAdapterHost adapter;
	BindFree(adapter);

	ResultStatus joined = adapter.JoinMulticast(Ipv4Address(224, 0, 0, 251));
	VHAL_CHECK(joined == ResultStatus::ok || joined == ResultStatus::noConnection);
	if (joined == ResultStatus::ok) {
		VHAL_CHECK_EQ(adapter.LeaveMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(adapter.JoinMulticast(Ipv4Address(10, 0, 0, 1)), ResultStatus::invalidParameter);
	adapter.Deinitialization();
}


// Close() stops the socket; Deinitialization() refuses every operation until SetParameters() runs again.
void TestCloseAndDeinitializationRefuse() {
	DatagramAdapterHost adapter;
	BindFree(adapter);
	VHAL_CHECK_EQ(adapter.Close(), ResultStatus::ok);

	Endpoint destination;
	destination.address = Ipv4Address(127, 0, 0, 1);
	destination.port = 9;
	std::span<const uint8> data;
	VHAL_CHECK_EQ(adapter.SendTo(destination, data), ResultStatus::noConnection);
	uint8 buffer[1] = {};
	VHAL_CHECK_EQ(adapter.ReceiveFrom(std::span<uint8>(buffer, 1)).Error(), ResultStatus::noConnection);
	VHAL_CHECK(adapter.GetLocalPort().IsErr());
	VHAL_CHECK_EQ(adapter.GetLocalPort().Error(), ResultStatus::noConnection);

	VHAL_CHECK_EQ(adapter.Deinitialization(), ResultStatus::ok);
	VHAL_CHECK_EQ(adapter.SendTo(destination, data), ResultStatus::noInit);
	VHAL_CHECK_EQ(adapter.ReceiveFrom(std::span<uint8>(buffer, 1)).Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(adapter.GetLocalPort().Error(), ResultStatus::noInit);
	VHAL_CHECK_EQ(adapter.JoinMulticast(Ipv4Address(224, 0, 0, 251)), ResultStatus::noInit);

	DatagramAdapter::Parameters parameters;
	VHAL_CHECK_EQ(adapter.SetParameters(parameters), ResultStatus::ok);
	VHAL_CHECK(adapter.GetLocalPort().IsOk());
	adapter.Deinitialization();
}


}


int main() {
	TestPortZeroGivesRealPort();
	TestSendAndReceiveReportTheSender();
	TestTruncationIsReported();
	TestNonBlockingReceiveTimesOut();
	TestMulticastJoinIsOkOrCleanError();
	TestCloseAndDeinitializationRefuse();
	return VhalCheck::Finish("TestDatagramHost");
}
