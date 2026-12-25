#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <string>
#include <vector>


// The open and the handshake of a connection: RFC 9293 section 3.10.1 (OPEN), 3.10.7.3 (SYN-SENT) and 3.10.7.4 (the other states), the
// retransmission of a SYN by RFC 6298 section 5, and the connect timeout of RFC 1122 section 4.2.3.5. Our initial sequence number is 1000
// and the peer's is 5000 unless a test says otherwise, so the numbers in the comments are plain sums.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpSocketSettings;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);
constexpr uint8 flagsAckPush = static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagPush);
constexpr uint8 flagsRstAck = static_cast<uint8>(TcpSegment::flagReset | TcpSegment::flagAcknowledge);
constexpr uint8 flagsFinAck = static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge);


// A SYN with the MSS option of 1460, sent once at the open: RFC 9293 3.10.1 gives the SYN with SEG.SEQ = ISS. The MSS option is the option of
// RFC 9293 3.7.1 and our segment size. The SYN has no ACK, so its acknowledgment is 0.
void SynCarriesTheMaximumSegmentSize() {
	TcpConnectionTest::Harness harness;
	harness.Open(1000U);
	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	VHAL_CHECK_EQ(taken[0].header.flags, TcpSegment::flagSyn);
	VHAL_CHECK_EQ(taken[0].header.sequence, 1000U);
	VHAL_CHECK_EQ(taken[0].header.maximumSegmentSize, 1460U);
	VHAL_CHECK(!taken[0].retransmission);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);

	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// The SYN,ACK of the peer, with ack 1001 (our SYN is acknowledged, RFC 9293 3.10.7.3 fourth step). The connection is established and
// sends one ACK: sequence 1001, acknowledgment 5001 (the peer's SYN takes 5000), and a window of 2048, the free space of the 2048-byte
// receive ring.
void SynAckIsAnsweredByAck() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8000U, 1200U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	VHAL_CHECK_EQ(taken[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(taken[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(taken[0].header.acknowledgment, 5001U);
	VHAL_CHECK_EQ(taken[0].header.window, 2048U);
	VHAL_CHECK_EQ(taken[0].data.size(), 0U);
}


// RFC 9293 3.10.7.3, first step: an ACK that is not in (SND.UNA, SND.NXT] is answered with a reset whose sequence is the ACK, unless it
// carries RST. With ISS 1000 and SND.NXT 1001, the ack 999 is at or before ISS and the ack 1002 is past SND.NXT. Both get a reset that has
// the RST flag only, and the connection stays in SYN-SENT.
void BadAckGetsReset() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 7000U, 999U), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 999U);
	VHAL_CHECK_EQ(reset.sourcePort, TcpConnectionTest::ourEndpoint.port);
	VHAL_CHECK_EQ(reset.destinationPort, TcpConnectionTest::peerEndpoint.port);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);

	VHAL_CHECK(harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 7000U, 1002U), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1002U);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);
}


// RFC 9293 3.10.7.3, second step: a RST with an acceptable ACK (ack 1001 acknowledges our SYN) refuses the connection. The connection is closed
// and the error is connectionRefused.
void ResetWithAcceptableAckRefuses() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsRstAck, 0U, 1001U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionRefused);
}


// RFC 9293 3.10.7.3, second step: a RST without an ACK is dropped, and so is a RST whose ACK is not acceptable (ack 999). Neither gets a reply,
// neither changes the state, and neither stores an error.
void ResetWithoutAcceptableAckIsDropped() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5000U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsRstAck, 0U, 999U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
}


// RFC 9293 3.10.7.3, fourth step: a SYN without an ACK is a simultaneous open. The connection enters SYN-RECEIVED and sends a SYN,ACK with
// sequence ISS (1000) and acknowledgment 5001. The peer's ACK of that SYN, ack 1001, establishes it (RFC 9293 3.10.7.4, fifth step).
void SimultaneousOpenEstablishes() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8000U, 1200U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::synReceived);

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	VHAL_CHECK_EQ(taken[0].header.flags, flagsSynAck);
	VHAL_CHECK_EQ(taken[0].header.sequence, 1000U);
	VHAL_CHECK_EQ(taken[0].header.acknowledgment, 5001U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8000U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 6298 section 2.1 gives a first timeout of one second, and section 5.5 doubles it after each expiry. The SYN is sent at 0, then at 1 s
// (the timeout of 1 s), then 2 s later at 3 s (the timeout doubled to 2 s), then 4 s later at 7 s (4 s). Between the due times nothing is sent.
void SynIsSentAgainAfterOneTwoAndFourSeconds() {
	TcpConnectionTest::Harness harness;
	harness.Open(1000U);

	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	harness.now = 999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK_EQ(again.size(), 1U);
	VHAL_CHECK(again[0].retransmission);
	VHAL_CHECK_EQ(again[0].header.flags, TcpSegment::flagSyn);
	VHAL_CHECK_EQ(again[0].header.sequence, 1000U);

	harness.now = 2999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 3000U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 6999U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 7000U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
}


// RFC 6298 section 5.7: when data starts after a SYN that timed out, a timeout below three seconds becomes three seconds. The SYN is lost once
// (the timeout doubles to 2 s), the SYN,ACK arrives at 1.5 s, and the first data of 3 bytes goes out at 1.5 s. Its timeout is 3 s, so the
// retransmission is due at 4.5 s and not at 3.5 s.
void LostSynGivesThreeSecondsForTheFirstData() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();
	harness.now = 1000U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 1500U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	VHAL_CHECK(harness.Write("abc").IsOk());
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	VHAL_CHECK_EQ(first[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(first[0].data.size(), 3U);
	VHAL_CHECK(!first[0].retransmission);

	harness.now = 4499U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 4500U;
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK_EQ(again.size(), 1U);
	VHAL_CHECK(again[0].retransmission);
	VHAL_CHECK_EQ(again[0].header.sequence, 1001U);
	VHAL_CHECK(TcpConnectionTest::TextOf(again[0]) == std::string("abc"));
}


// RFC 1122 section 4.2.3.5: a SYN that is not answered fails the connection after the connect timeout. With a timeout of 5 s the connection is
// still in SYN-SENT at 4.999 s, and it is closed with connectionTimedOut at 5 s, before the SYN due at 7 s.
void ConnectTimeoutEndsTheSynAfterItsLimit() {
	TcpConnectionTest::Harness harness;
	TcpSocketSettings settings;
	settings.connectTimeoutMs = 5000U;
	harness.Open(1000U, settings);
	harness.Take();

	harness.now = 4999U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);

	harness.now = 5000U;
	harness.connection.RunTimers(harness.now);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionTimedOut);
}


// RFC 9293 section 3.10.2: data given before the connection is established is queued in the send buffer and goes out after the handshake.
// The SYN is the only segment while the connection is in SYN-SENT. After the SYN,ACK the first segment carries the 5 bytes, with sequence
// 1001 and acknowledgment 5001, and the PSH flag, since it empties the buffer.
void DataGivenBeforeTheConnectionGoesOutAfterIt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	VHAL_CHECK(harness.Write("hello").IsOk());

	std::vector<TcpConnectionTest::Taken> syn = harness.Take();
	VHAL_CHECK_EQ(syn.size(), 1U);
	VHAL_CHECK_EQ(syn[0].header.flags, TcpSegment::flagSyn);
	VHAL_CHECK_EQ(syn[0].data.size(), 0U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> data = harness.Take();
	VHAL_CHECK_EQ(data.size(), 1U);
	VHAL_CHECK_EQ(data[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(data[0].header.acknowledgment, 5001U);
	VHAL_CHECK_EQ(data[0].header.flags, flagsAckPush);
	VHAL_CHECK(TcpConnectionTest::TextOf(data[0]) == std::string("hello"));
}


// RFC 9293 section 3.10.7.4, second step: a RST in SYN-RECEIVED refuses the connection when it was opened actively, and the error is
// connectionRefused. Our simultaneous open is an active open. The peer's SYN (5000, no ACK) puts us in SYN-RECEIVED with RCV.NXT 5001 and our
// SYN,ACK goes out with SEQ 1000; then a RST at 5001 is exact and refuses the connection.
void ResetInSynReceivedAfterAnActiveOpenIsRefused() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::synReceived);
	std::vector<TcpConnectionTest::Taken> synAck = harness.Take();
	VHAL_CHECK_EQ(synAck.size(), 1U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5001U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionRefused);
}


}


// RFC 9293 section 3.10.7.3, first step: SEG.ACK =< ISS is unacceptable, so a SYN,ACK whose ACK is our ISS (1000) gets a reset with that ACK as
// its sequence number, and the connection stays in SYN-SENT. Our SYN is not yet acknowledged, since SND.UNA is still ISS.
void AckEqualToIssGetsReset() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1000U, "", 8192U), reset));
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
	VHAL_CHECK_EQ(reset.sequence, 1000U);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);
}


// RFC 9293 section 3.10.4 and 3.10.7.4, fifth step, with a simultaneous open: a SYN without ACK puts us in SYN-RECEIVED, and a FIN queued there
// (ShutdownSend) waits for the handshake. The peer's ACK of our SYN (ack 1001) establishes it and the state is FIN-WAIT-1. Our FIN goes out at
// 1001, the peer's ACK of it (ack 1002) gives FIN-WAIT-2, and the peer's FIN gives TIME-WAIT. Had the FIN not been queued, the connection would
// be established and the peer's FIN would give CLOSE-WAIT.
void SimultaneousOpenThenCloseReachesTimeWait() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::synReceived);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	VHAL_CHECK(harness.connection.State() == TcpState::synReceived);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait1);

	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	if (fin.size() == 1U) {
		VHAL_CHECK_EQ(fin[0].header.flags, flagsFinAck);
		VHAL_CHECK_EQ(fin[0].header.sequence, 1001U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::finWait2);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1002U, "", 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::timeWait);
}


// LowerSegmentSize is for an established connection (RFC 1191 section 6.4): before the handshake it changes nothing. The SYN is not sent again,
// and the connection stays in SYN-SENT.
void LowerSegmentSizeBeforeTheHandshakeChangesNothing() {
	TcpConnectionTest::Harness harness;
	harness.Open(1000U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.connection.LowerSegmentSize(200U);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::synSent);
}


// The window of the SYN is the first send window and it sets MAX.SND.WND (RFC 9293 section 3.10.7.2 and 3.10.7.4). Our SND.UNA is 100001 after
// the handshake. MAX.SND.WND is 8000 (the SYN's window), so an ACK of 98001 is acceptable (RFC 5961 section 5) and gets no answer. With only
// the window of the handshake ACK (1000) it would not be acceptable, and the connection would answer it.
void PassiveOpenCountsTheWindowOfTheSynForTheAckRange() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	TcpSegment reset;
	harness.OpenPassive(peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8000U), 100000U);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 100001U, "", 1000U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	static_cast<void>(harness.Take());

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 98001U, "", 1000U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


int main() {
	LowerSegmentSizeBeforeTheHandshakeChangesNothing();
	PassiveOpenCountsTheWindowOfTheSynForTheAckRange();
	AckEqualToIssGetsReset();
	SimultaneousOpenThenCloseReachesTimeWait();
	ResetInSynReceivedAfterAnActiveOpenIsRefused();
	SynCarriesTheMaximumSegmentSize();
	SynAckIsAnsweredByAck();
	BadAckGetsReset();
	ResetWithAcceptableAckRefuses();
	ResetWithoutAcceptableAckIsDropped();
	SimultaneousOpenEstablishes();
	SynIsSentAgainAfterOneTwoAndFourSeconds();
	LostSynGivesThreeSecondsForTheFirstData();
	ConnectTimeoutEndsTheSynAfterItsLimit();
	DataGivenBeforeTheConnectionGoesOutAfterIt();
	return VhalCheck::Finish("TestTcpConnectionHandshake");
}
