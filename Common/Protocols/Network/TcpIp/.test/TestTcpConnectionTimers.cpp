#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <vector>


// The timers of a connection: TIME-WAIT, the FIN-WAIT-2 limit of a released socket, the give-up time, the probe of a zero window, and the
// rules that decide when a timer starts. Our initial sequence number is 1000 and the peer's is 5000, unless a test says otherwise.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsFinAck = static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge);
constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);


// Opens a connection with ISS 1000 and completes the handshake with the peer's ISS 5000. The connection is established: our next byte is
// 1001 and the peer's next byte is 5001.
void Establish(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer) {
	harness.Open(1000U);
	harness.Take();
	TcpSegment reset;
	harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U), reset);
	harness.Take();
}


// RFC 9293 section 3.10.7.4, first step, and the TIME-WAIT state of its eighth step. A segment that is not acceptable is answered and
// starts no timer. The connection enters TIME-WAIT at 0 and its 2 MSL time is 60 s. At 20 s a FIN with sequence 9000 arrives: RCV.NXT is
// 5002 and the window is 2048 bytes, so 9000 is outside it and the segment is not acceptable. It starts nothing, and the connection is
// closed at 60 s, not at 80 s.
void UnacceptableFinDoesNotRestartTimeWait() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.Take();

	harness.now = 20000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 9000U, 1002U), reset));
	harness.Take();

	harness.now = 59999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.now = 60000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


}


int main() {
	UnacceptableFinDoesNotRestartTimeWait();
	return VhalCheck::Finish("TestTcpConnectionTimers");
}
