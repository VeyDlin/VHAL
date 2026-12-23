#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <string>
#include <vector>


// The protection of a connection against blind resets, blind SYNs and blind ACKs (RFC 5961), and the floor of the peer's MSS option. Our
// ISS is 1000 and the peer's is 5000, so the receive window of 2048 bytes covers 5001 to 7048 and its right edge is 7049. Our SND.UNA and
// SND.NXT are 1001 after the handshake, and the peer's window is 8192. The clock stands at 0 unless a test moves it.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);


// Opens the connection and completes the handshake with the peer's SYN,ACK (sequence 5000, acknowledgment 1001, no MSS option), and takes
// the ACK of the handshake, so that the tests start with nothing owed.
void Establish(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer) {
	harness.Open(1000U);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	harness.Take();
}


// RFC 5961 section 3.2, step 1: a RST outside the receive window is dropped silently. The window is RCV.NXT 5001 to 7048, so 7049 (the right
// edge) and 4000 (before RCV.NXT) are both outside it. Neither changes the state, neither stores an error, and no ACK is owed.
void ResetOutsideTheWindowIsDroppedSilently() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 7049U, 0U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 4000U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 5961 section 3.2, step 3: a RST inside the window that is not at RCV.NXT is answered with a challenge ACK, and the connection stays
// established. The sequence 5002 is RCV.NXT + 1, inside the window. The ACK carries SEQ = SND.NXT = 1001 and ACK = RCV.NXT = 5001.
void ResetInsideTheWindowButNotExactGetsAChallengeAck() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	VHAL_CHECK_EQ(taken[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(taken[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(taken[0].header.acknowledgment, 5001U);
	VHAL_CHECK_EQ(taken[0].data.size(), 0U);
}


// RFC 5961 section 3.2, step 2 (and RFC 9293 3.10.7.4, second step): a RST at exactly RCV.NXT (5001) resets the connection, which is closed
// with connectionReset and sends nothing in answer.
void ResetAtRcvNxtResets() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5001U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionReset);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 5961 section 4.2: a SYN in a synchronized state is answered with a challenge ACK, whatever its sequence number, and the segment is dropped.
// A SYN at RCV.NXT (5001) is inside the window and a SYN at 9000 is outside it. Both get an ACK with SEQ 1001 and ACK 5001, and the
// connection stays established with no error.
void SynInASynchronizedStateGetsAChallengeAck() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5001U, 0U), reset));
	std::vector<TcpConnectionTest::Taken> inside = harness.Take();
	VHAL_CHECK_EQ(inside.size(), 1U);
	VHAL_CHECK_EQ(inside[0].header.flags, TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(inside[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(inside[0].header.acknowledgment, 5001U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 9000U, 0U), reset));
	std::vector<TcpConnectionTest::Taken> outside = harness.Take();
	VHAL_CHECK_EQ(outside.size(), 1U);
	VHAL_CHECK_EQ(outside[0].header.acknowledgment, 5001U);

	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::ok);
}


// RFC 5961 section 5.2: an ACK that is not in (SND.UNA - MAX.SND.WND, SND.NXT] is answered with an ACK, and the segment is dropped. Here
// SND.UNA is 1001, MAX.SND.WND is 8192 and sendMaximum is 1001 (nothing was sent), so the range is from 1001 - 8192 = 4294960105 (mod 2^32)
// up to 1001. An ACK of 1002 is beyond it, and an ACK of 4294960104 is one below it. Each is answered with ACK SEQ 1001 and ACK 5001, and the text
// that comes with the ACK is not received: the segment is dropped whole.
void AckOutsideTheRangeIsAnsweredAndDropped() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U, "xy"), reset));
	std::vector<TcpConnectionTest::Taken> beyond = harness.Take();
	VHAL_CHECK_EQ(beyond.size(), 1U);
	VHAL_CHECK_EQ(beyond[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(beyond[0].header.acknowledgment, 5001U);
	VHAL_CHECK(harness.Read(16) == std::string());

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 4294960104U, "xy"), reset));
	std::vector<TcpConnectionTest::Taken> below = harness.Take();
	VHAL_CHECK_EQ(below.size(), 1U);
	VHAL_CHECK_EQ(below[0].header.acknowledgment, 5001U);
	VHAL_CHECK(harness.Read(16) == std::string());
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 5961 section 5.2: an ACK inside the range that is older than SND.UNA (1000 lies between 4294960105 and 1001) is accepted as it always was:
// it is no duplicate and changes nothing, and no ACK is owed for it.
void OldAckInsideTheRangeIsNotAnswered() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1000U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 5961 section 7: no more than 10 challenge ACKs in 5 seconds. The interval counts from the open at time 0. Four SYNs, three ACKs beyond
// SND.NXT and two RSTs inside the window, all in the interval, share the limit: together they are the 10 that are answered. The eleventh, an
// ACK beyond SND.NXT at 4999, is not answered. At 5000 the interval is over and the next challenge is answered again, so the limit opens
// again, and so does the count: ten more are answered in the interval that starts at 5000, and the eleventh is not.
void ChallengeAcksShareTheLimitOfTenInFiveSeconds() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	for (uint32 index = 0U; index < 4U; index++) {
		harness.now = 100U + index;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5001U, 0U), reset));
		VHAL_CHECK_EQ(harness.Take().size(), 1U);
	}

	for (uint32 index = 0U; index < 3U; index++) {
		harness.now = 110U + index;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
		VHAL_CHECK_EQ(harness.Take().size(), 1U);
	}

	for (uint32 index = 0U; index < 2U; index++) {
		harness.now = 120U + index;
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5002U + index, 0U), reset));
		VHAL_CHECK_EQ(harness.Take().size(), 1U);
	}

	harness.now = 130U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagSyn, 5001U, 0U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	harness.now = 4999U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 5000U;
	for (uint32 index = 0U; index < 10U; index++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
		VHAL_CHECK_EQ(harness.Take().size(), 1U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 5961 section 7 with the exception of this implementation: an ACK for a segment that carries text is never limited (it answers a window
// probe). After ten challenge ACKs at time 100 the limit is spent. At 300 the peer sends 2048 bytes, which fill the receive ring: the ACK of
// them is the delayed ACK, due 200 ms later at 500, and it advertises a window of zero. At 600 the peer probes with one byte at 7049, the right
// edge, which is acceptable with a window of zero (RFC 9293 3.10.7.4, the special allowance). Its text is dropped, and the ACK is answered at
// once, inside the spent limit. The same ACK without text is still refused.
void AnswerToAProbeIsNeverLimited() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	harness.now = 100U;
	for (uint32 index = 0U; index < 10U; index++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1002U), reset));
		VHAL_CHECK_EQ(harness.Take().size(), 1U);
	}

	harness.now = 300U;
	std::string fill(2048U, 'a');
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, fill), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 500U;
	std::vector<TcpConnectionTest::Taken> delayed = harness.Take();
	VHAL_CHECK_EQ(delayed.size(), 1U);
	VHAL_CHECK_EQ(delayed[0].header.acknowledgment, 7049U);
	VHAL_CHECK_EQ(delayed[0].header.window, 0U);

	harness.now = 600U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 7049U, 1001U, "p", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> probe = harness.Take();
	VHAL_CHECK_EQ(probe.size(), 1U);
	VHAL_CHECK_EQ(probe[0].header.acknowledgment, 7049U);
	VHAL_CHECK_EQ(probe[0].header.window, 0U);

	// A segment with text that lies outside the window (SEG.SEQ 9000 is past the right edge 7049) is unacceptable, and its ACK is owed, although
	// the limit is spent: the text is what exempts it (RFC 5961 section 7).
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 9000U, 1001U, "q", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> outside = harness.Take();
	VHAL_CHECK_EQ(outside.size(), 1U);
	VHAL_CHECK_EQ(outside[0].header.acknowledgment, 7049U);
	VHAL_CHECK_EQ(outside[0].header.window, 0U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagAcknowledge, 7049U, 1002U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 9293 section 3.7.1: the peer's MSS option is the send segment size. This implementation takes an option below 64 as 64. The option of 10
// is therefore 64: 200 bytes written go out as segments of 64, 64 and 64, at SEQ 1001, 1065 and 1129. The fourth segment, of 8 bytes, waits:
// the Nagle rule (RFC 9293 3.7.4) holds a segment that is smaller than a full one while data is outstanding. The initial window of four
// segments of 64 bytes is 256 bytes (RFC 5681 section 3.1), which holds the 192 bytes sent.
void PeerMssBelowSixtyFourIsTakenAsSixtyFour() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U, 10U), reset));
	harness.Take();

	Result<uint32> written = harness.Write(std::string(200U, 'x'));
	VHAL_CHECK(written.IsOk());
	VHAL_CHECK_EQ(written.Value(), 200U);

	std::vector<TcpConnectionTest::Taken> data = harness.Take();
	VHAL_CHECK_EQ(data.size(), 3U);
	VHAL_CHECK_EQ(data[0].data.size(), 64U);
	VHAL_CHECK_EQ(data[0].header.sequence, 1001U);
	VHAL_CHECK_EQ(data[1].data.size(), 64U);
	VHAL_CHECK_EQ(data[1].header.sequence, 1065U);
	VHAL_CHECK_EQ(data[2].data.size(), 64U);
	VHAL_CHECK_EQ(data[2].header.sequence, 1129U);
}


}


int main() {
	ResetOutsideTheWindowIsDroppedSilently();
	ResetInsideTheWindowButNotExactGetsAChallengeAck();
	ResetAtRcvNxtResets();
	SynInASynchronizedStateGetsAChallengeAck();
	AckOutsideTheRangeIsAnsweredAndDropped();
	OldAckInsideTheRangeIsNotAnswered();
	ChallengeAcksShareTheLimitOfTenInFiveSeconds();
	AnswerToAProbeIsNeverLimited();
	PeerMssBelowSixtyFourIsTakenAsSixtyFour();
	return VhalCheck::Finish("TestTcpConnectionProtection");
}
