#include "DhcpServerTestSupport.h"
#include "DhcpTestSupport.h"
#include <Protocols/Network/TcpIp/DhcpClient.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The DHCP client and the DHCP server together, each on its own end of a simulated wire: the client takes a lease, renews it at T1 with a unicast
// REQUEST that the server acknowledges, and releases it; a server that restarts without authority leaves the client to lose its lease at expiry;
// a server that restarts with authority renews it. The client is the one of DhcpClient.h, the server the one of DhcpServer.h. Two clients on one
// wire are not in this test: a simulated link joins two ends only, and the server's choice between clients is tested in TestDhcpServerLeases.cpp.
using namespace DhcpServerTest;
using namespace InterfaceTest;


namespace {


// The two ends of the wire: the client on macA, the server on macB at 192.168.1.1. The client's interface has no address until the lease.
class Wire {
public:
	SimulatedLink clientLink{ macA };
	SimulatedLink serverLink{ macB };
	DhcpTest::DhcpInterface clientStack{ clientLink };
	ServerInterface serverStack{ serverLink };
	DhcpTest::DhcpClientType client{ clientStack, &DhcpTest::NextRandom };


	Wire() {
		SimulatedLink::Connect(clientLink, serverLink);
		AddressServer(serverStack);
	}
};


// Runs both ends for a few rounds: each interface takes the waiting frames, then its protocol takes its messages and runs its timers.
template <typename ServerType>
void Pump(Wire& wire, ServerType& server) {
	for (int round = 0; round < 8; round++) {
		wire.clientStack.Poll();
		wire.client.Poll();
		wire.serverStack.Poll();
		server.Poll();
	}
}


// Starts a fresh run at time 0: the random values are the transaction identifier, and the client's events and the server's leases are reset.
void StartRun() {
	simulatedNowMs = 0U;
	DhcpTest::ResetRandom();
	DhcpTest::QueueRandom(0x12345678U);
	DhcpTest::ResetEvents();
	ResetLeases();
}


}


// The first lease, its renewal at T1 (half of the one-hour lease), and the release. The server's lease events follow the client's: active at the
// acknowledgement, active again at the renewal, and inactive at the release.
static void TestClientBindsRenewsAndReleases() {
	StartRun();
	Wire wire;
	Server server(wire.serverStack);
	server.SetLeaseHandler(&RecordLease);
	VHAL_CHECK_EQ(server.Start(PoolSettings()), ResultStatus::ok);
	wire.client.SetEventHandler(&DhcpTest::RecordEvent);

	VHAL_CHECK_EQ(wire.client.Start(), ResultStatus::ok);
	Pump(wire, server);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK(wire.clientStack.GetAddress() == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);
	VHAL_CHECK_EQ(DhcpTest::eventCount, 1U);
	VHAL_CHECK(DhcpTest::eventLog[0] == TcpIp::DhcpEvent::bound);

	simulatedNowMs = 1800000U;
	Pump(wire, server);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK_EQ(DhcpTest::eventCount, 2U);
	VHAL_CHECK(DhcpTest::eventLog[1] == TcpIp::DhcpEvent::renewed);
	VHAL_CHECK_EQ(leaseEvents, 2U);
	VHAL_CHECK(leaseActive[1]);
	VHAL_CHECK_EQ(server.ActiveLeases(), 1U);

	VHAL_CHECK_EQ(wire.client.Release(), ResultStatus::ok);
	Pump(wire, server);
	VHAL_CHECK_EQ(leaseEvents, 3U);
	VHAL_CHECK(!leaseActive[2]);
	VHAL_CHECK(leaseAddress[2] == Ipv4Address(192U, 168U, 1U, 100U));
	VHAL_CHECK_EQ(server.ActiveLeases(), 0U);
	server.Stop();
}


// A server that restarts without authority has no binding for the client. The client's renewal at T1 and its rebinding at T2 get no answer, so the
// client keeps asking until its lease ends. Then it is lost and starts again from DISCOVER, and the new server offers the address again.
static void TestRestartWithoutAuthorityLosesLeaseAtExpiry() {
	StartRun();
	Wire wire;
	Server first(wire.serverStack);
	VHAL_CHECK_EQ(first.Start(PoolSettings()), ResultStatus::ok);
	wire.client.SetEventHandler(&DhcpTest::RecordEvent);
	VHAL_CHECK_EQ(wire.client.Start(), ResultStatus::ok);
	Pump(wire, first);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	first.Stop();

	Server restarted(wire.serverStack);
	VHAL_CHECK_EQ(restarted.Start(PoolSettings()), ResultStatus::ok);
	simulatedNowMs = 1800000U;
	Pump(wire, restarted);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::renewing);

	simulatedNowMs = 3150000U;
	Pump(wire, restarted);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::rebinding);

	simulatedNowMs = 3600000U;
	Pump(wire, restarted);
	VHAL_CHECK_EQ(DhcpTest::eventCount, 3U);
	VHAL_CHECK(DhcpTest::eventLog[1] == TcpIp::DhcpEvent::lost);
	VHAL_CHECK(DhcpTest::eventLog[2] == TcpIp::DhcpEvent::bound);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK(wire.clientStack.GetAddress() == Ipv4Address(192U, 168U, 1U, 100U));
	restarted.Stop();
}


// A server that restarts with authority answers the renewal of a client it has no binding for: the address is free, so it is acknowledged, and the
// client's lease is renewed without a loss.
static void TestRestartWithAuthorityRenews() {
	StartRun();
	Wire wire;
	Server first(wire.serverStack);
	VHAL_CHECK_EQ(first.Start(PoolSettings()), ResultStatus::ok);
	wire.client.SetEventHandler(&DhcpTest::RecordEvent);
	VHAL_CHECK_EQ(wire.client.Start(), ResultStatus::ok);
	Pump(wire, first);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	first.Stop();

	TcpIp::DhcpServerSettings authoritative = PoolSettings();
	authoritative.authoritative = true;
	Server restarted(wire.serverStack);
	VHAL_CHECK_EQ(restarted.Start(authoritative), ResultStatus::ok);
	simulatedNowMs = 1800000U;
	Pump(wire, restarted);
	VHAL_CHECK(wire.client.GetState() == TcpIp::DhcpState::bound);
	VHAL_CHECK_EQ(DhcpTest::eventCount, 2U);
	VHAL_CHECK(DhcpTest::eventLog[1] == TcpIp::DhcpEvent::renewed);
	VHAL_CHECK_EQ(restarted.ActiveLeases(), 1U);
	restarted.Stop();
}


int main() {
	TestClientBindsRenewsAndReleases();
	TestRestartWithoutAuthorityLosesLeaseAtExpiry();
	TestRestartWithAuthorityRenews();
	return VhalCheck::Finish("TestDhcpClientWithServer");
}
