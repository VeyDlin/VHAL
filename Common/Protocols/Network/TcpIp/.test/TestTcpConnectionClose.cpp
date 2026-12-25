#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <string>
#include <vector>


// The close of a connection, one test for each path of the state diagram of RFC 9293 section 3.3.2 (figure 5), the rules of the CLOSE and
// the RECEIVE calls of RFC 9293 sections 3.10.3 and 3.10.4, the TIME-WAIT state of section 3.6.1 and RFC 1122 section 4.2.2.13, and the
// half-closed connection of RFC 9293 section 3.6.1. The FIN-WAIT-2 limit of a released socket is ours, not an RFC rule. Our initial sequence
// number is 1000 and the peer's is 5000, so after the SYN the peer's next byte is 5001, and our next is 1001, unless a test says otherwise.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsFinAck = static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge);
constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);


// Opens a connection with ISS 1000 and completes the handshake with the peer's ISS 5000, taking the ACK that follows the SYN,ACK. The
// connection is established, our next sequence number is 1001 and we expect 5001 next from the peer.
void Establish(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer, uint32 ourInitial, uint32 peerInitial) {
	harness.Open(ourInitial);
	harness.Take();
	TcpSegment reset;
	harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), peerInitial, ourInitial + 1U, "", 8192U), reset);
	harness.Take();
}


// RFC 9293 figure 5 and section 3.10.7.4: the peer closes first. Its FIN moves the connection to CLOSE-WAIT, and the FIN is acknowledged with
// ack 5002. Our CLOSE moves it to LAST-ACK and sends our FIN with sequence 1001. The peer's ACK of that FIN, ack 1002, closes it.
void PeerClosesFirst() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK(harness.connection.Status().peerClosed);
	std::vector<TcpConnectionTest::Taken> acknowledged = harness.Take();
	VHAL_CHECK_EQ(acknowledged.size(), 1U);
	VHAL_CHECK_EQ(acknowledged[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(acknowledged[0].header.acknowledgment, 5002U);

	std::array<uint8, 8> buffer{};
	Result<uint32> none = harness.connection.Receive(buffer);
	VHAL_CHECK(none.IsErr());
	VHAL_CHECK(none.Error() == ResultStatus::connectionClosed);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	VHAL_CHECK_EQ(fin[0].header.flags, flagsFinAck);
	VHAL_CHECK_EQ(fin[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(fin[0].header.acknowledgment, 5002U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5002U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
}


// RFC 9293 figure 5 and section 3.10.4: we close first. The CLOSE sends our FIN with sequence 1001 and moves the connection to FIN-WAIT-1. The
// peer's ACK of the FIN, ack 1002, moves it to FIN-WAIT-2 without a segment. The peer's FIN moves it to TIME-WAIT, and our ACK of it is ack
// 5002. TIME-WAIT lasts 2 MSL: 60 s with the 30 s of the tests, and then the connection is closed.
void WeCloseFirst() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);
	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	VHAL_CHECK_EQ(fin[0].header.flags, flagsFinAck);
	VHAL_CHECK_EQ(fin[0].header.sequence, 1001U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 100U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5002U);

	harness.now = 100U + 59999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.now = 100U + 60000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 9293 figure 5 and section 3.10.7.4: both close at once. Our FIN is in flight in FIN-WAIT-1 when the peer's FIN arrives without acknowledging
// it, so the connection enters CLOSING and acknowledges the FIN. The ACK of our FIN, ack 1002, then enters TIME-WAIT.
void BothCloseAtOnce() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closing);
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5002U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5002U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
}


// RFC 9293 section 3.10.7.4: the peer's FIN carries the ACK of our FIN (ack 1002). Both steps happen in one segment: FIN-WAIT-1 goes to
// FIN-WAIT-2 on the ACK and then to TIME-WAIT on the FIN, so the connection is in TIME-WAIT after one arrival.
void FinWithAckOfOurs() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5002U);
}


// RFC 9293 section 3.10.7.4, TIME-WAIT: the only segment that arrives is a retransmission of the peer's FIN, which is acknowledged and restarts
// the 2 MSL timer. The FIN in TIME-WAIT at 50 s restarts it, so the connection is still in TIME-WAIT at 60 s and closes at 110 s.
void FinSentAgainInTimeWait() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.Take();

	harness.now = 50000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5002U);

	harness.now = 60000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.now = 110000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 9293 section 3.6.1: after our FIN the peer may still send, and we receive. In FIN-WAIT-2 the peer's data 'xyz' (5001 to 5003) is taken
// into the receive buffer, acknowledged with 5004, and read by the application. A Send after our CLOSE returns connectionClosed.
void HalfClosedWeStillReceive() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "xyz"), reset));
	// The three bytes are less than two full segments, so their ACK waits for the delayed-ACK time of 200 ms (RFC 9293 section 3.8.6.3).
	harness.now = 200U;
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5004U);
	VHAL_CHECK(harness.Read(8) == std::string("xyz"));

	Result<uint32> sent = harness.Write("a");
	VHAL_CHECK(sent.IsErr());
	VHAL_CHECK(sent.Error() == ResultStatus::connectionClosed);
}


// RFC 9293 section 3.6.1: after the peer's FIN we may still send. In CLOSE-WAIT the 3 bytes 'abc' go out with sequence 1001 and acknowledgment
// 5002, with the PSH flag, since they empty the buffer.
void HalfClosedWeStillSend() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U), reset));
	harness.Take();
	VHAL_CHECK(harness.Write("abc").IsOk());
	std::vector<TcpConnectionTest::Taken> data = harness.Take();
	VHAL_CHECK_EQ(data.size(), 1U);
	VHAL_CHECK_EQ(data[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(data[0].header.acknowledgment, 5002U);
	VHAL_CHECK(TcpConnectionTest::TextOf(data[0]) == std::string("abc"));
}


// RFC 1122 section 4.2.2.13 and RFC 2525 section 2.17: a CLOSE while received data is still unread must send a RST, since the data is lost.
// The peer's 3 bytes stay unread, and Release sends a RST with the sequence of SND.NXT, 1001, and the connection is closed after it is sent.
void ReleaseWithUnreadBytesResets() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc"), reset));
	harness.Take();

	harness.connection.Release(harness.now);
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(rst[0].header.sequence, 1001U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 1122 section 4.2.2.13: after the application has closed, data that arrives must be answered with a RST. The Release sends our FIN first
// (sequence 1001, state FIN-WAIT-1, SND.NXT 1002). The peer's 3 bytes of data at 5001 get a RST with sequence 1002, and the connection is closed.
void TextForReleasedSocketResets() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	harness.connection.Release(harness.now);
	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	VHAL_CHECK_EQ(fin[0].header.flags, flagsFinAck);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);

	TcpSegment reset;
	VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "xyz"), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1002U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// RFC 9293 section 3.10.7.4 leaves the time in FIN-WAIT-2 open, and our limit is 2 MSL (60 s) after the last segment for a released socket,
// so a peer that never closes does not hold the slot. The ACK at 100 ms starts the count. At 60.099 s the connection is still in FIN-WAIT-2, at
// 60.1 s it is closed, and a late segment then gets the RST of a closed port (RFC 9293 section 3.10.7.1).
void FinWait2OfAReleasedSocketEnds() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	harness.connection.Release(harness.now);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 100U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);

	harness.now = 100U + 59999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);
	harness.now = 100U + 60000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);

	VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1002U);
}


// The whole transfer and the close with the initial sequence numbers 0xFFFFFFF0 on both sides, so every number passes 2^32 (RFC 9293 section
// 3.4). Our SYN takes 0xFFFFFFF0 and the peer's SYN,ACK acknowledges 0xFFFFFFF1. We send 32 bytes at 0xFFFFFFF1; the peer's ACK of them is
// 0x11, which is 0xFFFFFFF1 + 32 wrapped. The peer sends 16 bytes at 0xFFFFFFF1 (acknowledged with 0x1) and then its FIN at 0x1. Our ACK of the
// FIN is 0x2, our FIN has sequence 0x11, and the peer's ACK of it, 0x12, closes the connection.
void SequenceWrapTransferAndClose() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(0xFFFFFFF0U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 0xFFFFFFF0U, 0xFFFFFFF1U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	VHAL_CHECK_EQ(ack[0].header.sequence, 0xFFFFFFF1U);
	VHAL_CHECK_EQ(ack[0].header.acknowledgment, 0xFFFFFFF1U);

	VHAL_CHECK(harness.Write("0123456789abcdef0123456789abcdef").IsOk());
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	VHAL_CHECK_EQ(sent[0].header.sequence, 0xFFFFFFF1U);
	VHAL_CHECK_EQ(sent[0].data.size(), 32U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 0xFFFFFFF1U, 0x11U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 0xFFFFFFF1U, 0x11U, "sixteen bytes!!!"), reset));
	// Sixteen bytes are less than two full segments, so their ACK waits for the delayed-ACK time of 200 ms (RFC 9293 section 3.8.6.3).
	harness.now = 200U;
	std::vector<TcpConnectionTest::Taken> received = harness.Take();
	VHAL_CHECK_EQ(received.size(), 1U);
	VHAL_CHECK_EQ(received[0].header.acknowledgment, 0x1U);
	VHAL_CHECK(harness.Read(32) == std::string("sixteen bytes!!!"));

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 0x1U, 0x11U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	VHAL_CHECK_EQ(fin[0].header.flags, flagsFinAck);
	VHAL_CHECK_EQ(fin[0].header.sequence, 0x11U);
	VHAL_CHECK_EQ(fin[0].header.acknowledgment, 0x2U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 0x2U, 0x12U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
}


}


// RFC 9293 section 3.10.7.4, second step: a RST in CLOSING, LAST-ACK and TIME-WAIT closes the connection. Each path below ends with the peer's
// RST at its exact RCV.NXT. With an empty send ring the state is closed and the stored error is ok. With the byte 'q' still in the ring, never
// acknowledged, the byte was lost, so the error is connectionReset (plan point H). (In the states before, a RST gives connectionReset too.)
void ResetInClosingLastAckAndTimeWaitCloses() {
	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		VHAL_CHECK(harness.Write("q").IsOk());
		harness.connection.ShutdownSend();
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closing);
		VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1001U, "", 8192U), reset) == false);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
		harness.connection.ShutdownSend();
		VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
		VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1001U, "", 8192U), reset) == false);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		harness.connection.ShutdownSend();
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
		VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1002U, "", 8192U), reset) == false);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
	}
}


// RFC 2525 section 2.17 and RFC 9293 section 3.6.1: Release with unread bytes loses them, so the connection sends its RST and is closed at once.
// Nothing else is sent: the state is closed as soon as Release returns, and the RST is given once, by the next NextSegment. The interface
// calls Sent for it even when the link refused it, so the slot is free.
void ReleaseWithUnreadBytesClosesAtOnce() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc"), reset));
	harness.Take();

	harness.connection.Release(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	if (rst.size() == 1U) {
		VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
		VHAL_CHECK_EQ(rst[0].header.sequence, 1001U);
	}

	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 9293 section 3.10.5: ABORT in ESTABLISHED sends <SEQ=SND.NXT><CTL=RST> and deletes the connection, which is then closed with the error
// connectionReset. SND.NXT is 1001 after the handshake.
void AbortInEstablishedSendsAReset() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(harness.connection.Abort(reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1001U);
	VHAL_CHECK_EQ(reset.sourcePort, TcpConnectionTest::ourEndpoint.port);
	VHAL_CHECK_EQ(reset.destinationPort, TcpConnectionTest::peerEndpoint.port);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 9293 section 3.10.5: ABORT in SYN-SENT sends no reset, since the peer has no connection, and deletes the connection.
void AbortInSynSentSendsNoReset() {
	TcpConnectionTest::Harness harness;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.connection.Abort(reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 9293 section 3.10.5 gives "ok" for ABORT in LAST-ACK, but where text is still in the send ring this class sends the RST. A LAST-ACK with
// text in the ring is the CLOSE-WAIT of the RFC, whose ABORT sends the reset and reports it. The
// peer closes first, so the connection is in CLOSE-WAIT. We write 100 bytes that are not sent yet, and CLOSE moves it to LAST-ACK with them in
// the ring. ABORT sends RST with SEQ = SND.NXT = 1001, and the error is connectionReset.
void AbortInLastAckWithUnsentTextResets() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK(harness.Write(std::string(100U, 'u')).IsOk());
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::lastAck);

	VHAL_CHECK(harness.connection.Abort(reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1001U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
}


// The same ABORT in LAST-ACK with no text in the send ring sends nothing and closes with no error: the FIN alone is not text that the
// application could lose (RFC 9293 section 3.10.5, LAST-ACK, with text not in the ring).
void AbortInLastAckWithEmptyRingSendsNoReset() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::lastAck);

	VHAL_CHECK(!harness.connection.Abort(reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
}


// ABORT in CLOSING sends a RST while text is in the send ring, since that text was never acknowledged. We send the byte 'q' with our FIN in one
// segment (SEQ 1001, the byte at 1001 and the FIN at 1002), so SND.NXT is 1003. The peer's FIN arrives with ACK 1001, which acknowledges
// nothing of ours, so the connection moves from FIN-WAIT-1 to CLOSING with the byte unacknowledged. ABORT sends RST with SEQ = SND.NXT = 1003,
// and the error is connectionReset.
void AbortInClosingWithUnacknowledgedTextResets() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.Write("q").IsOk());
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	VHAL_CHECK_EQ(sent[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(sent[0].data.size(), 1U);
	VHAL_CHECK(sent[0].header.Has(TcpSegment::flagFin));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closing);

	VHAL_CHECK(harness.connection.Abort(reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1003U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
}


// RFC 9293 section 3.10.7.4, second step, with plan point H: a RST in LAST-ACK with text that was never sent gives connectionReset. The peer
// closes first, we write 100 bytes that are not sent, and CLOSE moves the connection to LAST-ACK with them in the ring. The peer's RST at its
// exact RCV.NXT (5002) closes the connection with the error, and the text is not sent.
void ResetInLastAckWithUnsentTextIsReported() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK(harness.Write(std::string(100U, 'u')).IsOk());
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::lastAck);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
}


// RFC 9293 section 3.10.7.4, second step: a RST in CLOSING and in LAST-ACK closes the connection without an error when the send ring is empty.
// What is not acknowledged there is only our FIN, which is no text of the ring, so the error stays ok (plan point H).
void ResetWithOnlyTheFinUnacknowledgedCloses() {
	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		harness.connection.ShutdownSend();
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closing);
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
		VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
		harness.Take();
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
	}
}


// RFC 2525 section 2.17 and RFC 1122 section 4.2.2.13 in CLOSE-WAIT (the peer's FIN carries three bytes that stay unread): Release closes the
// connection at once and keeps its RST, which is given once with the sequence SND.NXT, 1001 (plan point J).
void ReleaseInCloseWaitWithUnreadBytesClosesAtOnce() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "abc", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	harness.Take();

	harness.connection.Release(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	if (rst.size() == 1U) {
		VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
		VHAL_CHECK_EQ(rst[0].header.sequence, 1001U);
	}

	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 2525 section 2.17 and plan point J in the three states after the close of the peer: LAST-ACK, CLOSING and TIME-WAIT. Each one has three
// bytes of the peer that stay unread. Release closes the connection at once and sends the RST with the sequence of SND.NXT, 1002 after our FIN.
void ReleaseWithUnreadBytesClosesAtOnceInLastAckClosingAndTimeWait() {
	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc", 8192U), reset));
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5004U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
		VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
		VHAL_CHECK(harness.connection.State() == TcpState::lastAck);
		harness.Take();

		harness.connection.Release(harness.now);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		std::vector<TcpConnectionTest::Taken> rst = harness.Take();
		VHAL_CHECK_EQ(rst.size(), 1U);
		if (rst.size() == 1U) {
			VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
			VHAL_CHECK_EQ(rst[0].header.sequence, 1002U);
		}
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc", 8192U), reset));
		VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
		harness.Take();
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5004U, 1001U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::closing);

		harness.connection.Release(harness.now);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		std::vector<TcpConnectionTest::Taken> rst = harness.Take();
		VHAL_CHECK_EQ(rst.size(), 1U);
		if (rst.size() == 1U) {
			VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
			VHAL_CHECK_EQ(rst[0].header.sequence, 1002U);
		}
	}

	{
		TcpConnectionTest::Harness harness;
		TcpConnectionTest::Peer peer;
		Establish(harness, peer, 1000U, 5000U);
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc", 8192U), reset));
		VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
		harness.Take();
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5004U, 1002U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::finWait2);
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5004U, 1002U, "", 8192U), reset));
		VHAL_CHECK(harness.connection.State() == TcpState::timeWait);

		harness.connection.Release(harness.now);
		VHAL_CHECK(harness.connection.State() == TcpState::closed);
		std::vector<TcpConnectionTest::Taken> rst = harness.Take();
		VHAL_CHECK_EQ(rst.size(), 1U);
		if (rst.size() == 1U) {
			VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
			VHAL_CHECK_EQ(rst[0].header.sequence, 1002U);
		}
	}
}


// The link refuses the segment that the connection gives out at harness.now, so nothing is Sent: the output of the test stands for the frame
// that the link did not take. The segment is returned for the tests that check it.
TcpIp::TcpConnection::TcpOutgoing RefusedNextSegment(TcpConnectionTest::Harness& harness) {
	harness.connection.RunTimers(harness.now);
	TcpIp::TcpConnection::TcpOutgoing outgoing;
	VHAL_CHECK(harness.connection.NextSegment(harness.now, outgoing));
	return outgoing;
}


// Our 500 bytes at 1001 are taken by the link. A time-out at 5000 ms sets SND.NXT back to SND.UNA, and the link refuses the retransmission, so
// SND.NXT stays at 1001 while the highest number sent is 1501. The peer may have the 500 bytes (its ACK may be lost), so its RCV.NXT may be 1501.
// RFC 9293 section 3.10.5 gives the RST the sequence number SND.NXT, which here means the highest number sent: a RST at 1001 lies before RCV.NXT,
// and RFC 5961 section 3.2 has the peer discard it. The sequence of the RST is therefore 1501.
void AbortAfterRefusedRetransmissionCarriesTheHighestSent() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);
	VHAL_CHECK_EQ(harness.Write(std::string(500U, 'x')).Value(), 500U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 5000U;
	VHAL_CHECK_EQ(RefusedNextSegment(harness).header.sequence, 1001U);
	TcpSegment reset;
	VHAL_CHECK(harness.connection.Abort(reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1501U);
}


// The same refused retransmission, then the peer's text arrives for a released socket. The RST of that answer carries the highest number sent,
// 1501, since the FIN was not sent yet (RFC 1122 section 4.2.2.13, RFC 9293 section 3.10.5).
void TextForReleasedSocketAfterRefusedRetransmissionCarriesTheHighestSent() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);
	VHAL_CHECK_EQ(harness.Write(std::string(500U, 'x')).Value(), 500U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 5000U;
	RefusedNextSegment(harness);
	harness.connection.Release(harness.now);
	TcpSegment reset;
	VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "xyz"), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1501U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// The same refused retransmission, then the application lets the handle go with 3 bytes of the peer unread. Release closes the connection at
// once, and the RST that it leaves pending, given by the next NextSegment, carries the highest number sent, 1501.
void ReleaseWithUnreadBytesAfterRefusedRetransmissionCarriesTheHighestSent() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);
	VHAL_CHECK_EQ(harness.Write(std::string(500U, 'x')).Value(), 500U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 5000U;
	RefusedNextSegment(harness);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "abc"), reset));
	harness.connection.Release(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(rst[0].header.sequence, 1501U);
}


// The same refused retransmission, then the application releases the connection and the peer answers nothing for the give-up time. The
// connection gives up, and the RST that a released connection sends when it gives up (RFC 9293 section 3.8.6.1, MUST-37) carries the highest
// number sent.
void GiveUpOfReleasedConnectionAfterRefusedRetransmissionCarriesTheHighestSent() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);
	VHAL_CHECK_EQ(harness.Write(std::string(500U, 'x')).Value(), 500U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 5000U;
	RefusedNextSegment(harness);
	harness.connection.Release(harness.now);
	harness.now = 5000U + TcpConnectionTest::testLimits.giveUpMs;
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(rst[0].header.sequence, 1501U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// A window probe is running: the peer ACKs 50 of our 100 bytes with a window of zero, the retransmission time-out finds the window closed and
// starts the probes, and the first probe is sent at 60 s. While the probe timer runs, SND.NXT is the number of a RST, 1051 (the peer has not
// taken the probe's byte), not the highest number sent, 1101.
void StartProbe(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer) {
	Establish(harness, peer, 1000U, 5000U);
	VHAL_CHECK_EQ(harness.Write(std::string(100U, 'x')).Value(), 100U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1051U, "", 0U), reset));
	harness.now = 5000U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 60000U;
	std::vector<TcpConnectionTest::Taken> probe = harness.Take();
	VHAL_CHECK_EQ(probe.size(), 1U);
	VHAL_CHECK_EQ(probe[0].data.size(), 1U);
	VHAL_CHECK_EQ(probe[0].header.sequence, 1051U);
}


void AbortWhileProbingCarriesSndNxt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	StartProbe(harness, peer);
	TcpSegment reset;
	VHAL_CHECK(harness.connection.Abort(reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1051U);
}


// The probe is running when the application releases the connection with 3 bytes of the peer unread. The RST that is left pending carries
// SND.NXT, 1051, which Release reads before it closes the connection (Close clears the probe).
void ReleaseWithUnreadBytesWhileProbingCarriesSndNxt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	StartProbe(harness, peer);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1051U, "abc", 0U), reset));
	harness.connection.Release(harness.now);
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(rst[0].header.sequence, 1051U);
}


// The probe is running when the application releases the connection and the peer answers nothing for the give-up time: the RST of the give-up
// carries SND.NXT, 1051, the number read before the connection is closed.
void GiveUpOfReleasedConnectionWhileProbingCarriesSndNxt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	StartProbe(harness, peer);
	harness.connection.Release(harness.now);
	harness.now = 60000U + TcpConnectionTest::testLimits.giveUpMs;
	std::vector<TcpConnectionTest::Taken> rst = harness.Take();
	VHAL_CHECK_EQ(rst.size(), 1U);
	VHAL_CHECK_EQ(rst[0].header.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(rst[0].header.sequence, 1051U);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// The first soft error is the one that a connection gives up with: the time-out reports it instead of the later one (TcpConnection::SoftError,
// TimeoutFailure). Our data is unacknowledged from time 0, so the give-up time of 100 s passes at 100000 ms.
void SoftErrorKeepsTheFirstOne() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK_EQ(harness.Write("abc").Value(), 3U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	harness.connection.SoftError(ResultStatus::networkIsUnreachable);
	harness.connection.SoftError(ResultStatus::connectionRefused);

	harness.now = 100000U;
	static_cast<void>(harness.Take());
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::networkIsUnreachable);
}


// The release of a connection that a reset has closed sends nothing. The unread bytes stay readable, and the RST that the peer sent was the
// last segment (TcpConnection::Release, RFC 1122 section 4.2.2.13 for the RST that a release with unread bytes gives).
void ReleaseOfAResetConnectionSendsNothing() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "xy"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5003U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);

	harness.connection.Release(harness.now);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.Read(8) == "xy");
}


// A released socket in TIME-WAIT keeps the time of the FIN that it took: the peer's repeated FIN gets its ACK, and it does not start the two
// MSL again (TcpConnection::ArriveSynchronized, the TIME-WAIT paragraph of RFC 9293 section 3.10.7.4 with our rule for a released socket).
void RepeatedFinOfAReleasedSocketDoesNotRestartTimeWait() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	harness.connection.Release(harness.now);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));

	harness.now = 10000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
	harness.Take();

	harness.now = 20000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	// Two MSL (60 s) from the taken FIN at 10 s, which is 70 s.
	harness.now = 70000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
}


// The status of a connection that has asked for its FIN has no room to write: Send refuses, and so does a writer that waits (Status).
void WritableIsZeroAfterTheFin() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 1000U, 5000U);

	VHAL_CHECK(harness.connection.Status().writable > 0U);
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK_EQ(harness.connection.Status().writable, 0U);
}


int main() {
	SoftErrorKeepsTheFirstOne();
	ReleaseOfAResetConnectionSendsNothing();
	RepeatedFinOfAReleasedSocketDoesNotRestartTimeWait();
	WritableIsZeroAfterTheFin();
	AbortAfterRefusedRetransmissionCarriesTheHighestSent();
	TextForReleasedSocketAfterRefusedRetransmissionCarriesTheHighestSent();
	ReleaseWithUnreadBytesAfterRefusedRetransmissionCarriesTheHighestSent();
	GiveUpOfReleasedConnectionAfterRefusedRetransmissionCarriesTheHighestSent();
	AbortWhileProbingCarriesSndNxt();
	ReleaseWithUnreadBytesWhileProbingCarriesSndNxt();
	GiveUpOfReleasedConnectionWhileProbingCarriesSndNxt();
	AbortInEstablishedSendsAReset();
	AbortInSynSentSendsNoReset();
	AbortInLastAckWithUnsentTextResets();
	AbortInLastAckWithEmptyRingSendsNoReset();
	AbortInClosingWithUnacknowledgedTextResets();
	ResetInClosingLastAckAndTimeWaitCloses();
	ResetInLastAckWithUnsentTextIsReported();
	ResetWithOnlyTheFinUnacknowledgedCloses();
	ReleaseInCloseWaitWithUnreadBytesClosesAtOnce();
	ReleaseWithUnreadBytesClosesAtOnceInLastAckClosingAndTimeWait();
	ReleaseWithUnreadBytesClosesAtOnce();
	PeerClosesFirst();
	WeCloseFirst();
	BothCloseAtOnce();
	FinWithAckOfOurs();
	FinSentAgainInTimeWait();
	HalfClosedWeStillReceive();
	HalfClosedWeStillSend();
	ReleaseWithUnreadBytesResets();
	TextForReleasedSocketResets();
	FinWait2OfAReleasedSocketEnds();
	SequenceWrapTransferAndClose();
	return VhalCheck::Finish("TestTcpConnectionClose");
}
