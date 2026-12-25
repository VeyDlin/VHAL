#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstring>
#include <span>
#include <string>
#include <vector>


// The transfer of a connection: the sequence numbers, the windows, the segments that are sent, and the acknowledgments that are owed. Each
// test states the rule of RFC 9293 that it covers, and its expected values are worked out by hand in the comments. Unless a test says
// otherwise, our ISS is 1000, the peer's ISS is 5000, the peer's window is 8192 and no MSS option is sent, so the segment size is 536, the
// initial congestion window is 2144 (four segments, RFC 5681 section 3.1), and the first byte of our data is 1001 and of the peer's 5001.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsAck = TcpSegment::flagAcknowledge;
constexpr uint8 flagsAckPush = static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagPush);
constexpr uint8 flagsAckPushFin = static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagPush | TcpSegment::flagFin);
constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);
constexpr uint8 flagsFinAck = static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge);


// The counts of the wrap test. A chunk is 65535 bytes, the largest segment and the largest ring, and 32769 chunks make 2147516415 bytes:
// that is more than 2^31 = 2147483648, so the sequence distance of both sides passes 2^31 (32768 chunks make 2147450880, less than 2^31).
constexpr uint32 chunkBytes = 65535U;
constexpr uint32 chunkCount = 32769U;


// Our initial sequence number is 0xFFFFF000, so our sequence numbers pass 2^32 too; the peer's is 0x40000000.
constexpr uint32 ourInitial = 0xFFFFF000U;
constexpr uint32 peerInitial = 0x40000000U;


// A segment with a given data span, for the transfers of more than the Peer's payload store.
TcpSegment Segment(uint8 flags, uint32 sequence, uint32 acknowledgment, std::span<const uint8> data, uint16 window) {
	TcpSegment segment;
	segment.sourcePort = TcpConnectionTest::peerEndpoint.port;
	segment.destinationPort = TcpConnectionTest::ourEndpoint.port;
	segment.sequence = sequence;
	segment.acknowledgment = acknowledgment;
	segment.flags = flags;
	segment.window = window;
	segment.data = data;
	return segment;
}


// The fill of the chunks: byte i is (7 * i) mod 256. The period is 256 and the pattern shifts with any byte that is taken from the wrong place.
void FillPattern(std::vector<uint8>& pattern) {
	for (std::size_t index = 0U; index < pattern.size(); index++) {
		pattern[index] = static_cast<uint8>((index * 7U) & 0xFFU);
	}
}


// Opens with ISS 1000, takes the SYN, delivers the SYN,ACK with the peer's ISS 5000 and the given window and settings, and takes the ACK.
void Establish(TcpConnectionTest::Harness& harness, TcpConnectionTest::Peer& peer, uint16 window = 8192U, const TcpIp::TcpSocketSettings& settings = TcpIp::TcpSocketSettings()) {
	harness.Open(1000U, settings);
	harness.Take();
	TcpSegment reset;
	harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", window), reset);
	harness.Take();
}


// RFC 9293 section 3.3.1 and 3.4: the sequence numbers are modulo 2^32, and a comparison holds while the distance is below 2^31. Both sides
// send and receive 2147516415 bytes, so the distance from the initial numbers is more than 2^31, and our sequence numbers pass 2^32 on the
// way. The distance of our SND.NXT from ISS is 0x80007FFF bytes, so SND.NXT ends at 0xFFFFF001 + 0x80007FFF mod 2^32 = 0x80007000, and the
// peer's next byte ends at 0x40000001 + 0x80007FFF = 0xC0008000. The check of each chunk is a memcmp with the pattern, so a byte that is
// taken from a shifted place is seen at once.
void SequenceDistancePast2GiB() {
	TcpConnectionTest::Harness harness(chunkBytes);
	TcpConnectionTest::Peer peer;
	harness.limits.maximumSendSegmentBytes = 65535U;
	harness.Open(ourInitial);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, peerInitial, ourInitial + 1U, "", 65535U, 65535U), reset));
	std::vector<TcpConnectionTest::Taken> handshake = harness.Take();
	VHAL_CHECK_EQ(handshake.size(), 1U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);

	std::vector<uint8> pattern(chunkBytes);
	FillPattern(pattern);
	std::vector<uint8> received(chunkBytes);
	uint32 ourNext = ourInitial + 1U;
	uint32 peerNext = peerInitial + 1U;
	uint32 lastSequence = 0U;
	uint32 lastAcknowledgment = 0U;
	for (uint32 round = 0U; round < chunkCount; round++) {
		Result<uint32> written = harness.connection.Send(pattern);
		VHAL_CHECK(written.IsOk());
		VHAL_CHECK_EQ(written.Value(), chunkBytes);

		std::vector<TcpConnectionTest::Taken> sent = harness.Take();
		VHAL_CHECK_EQ(sent.size(), 1U);
		if (sent.size() == 1U) {
			VHAL_CHECK_EQ(sent[0].header.sequence, ourNext);
			VHAL_CHECK_EQ(sent[0].data.size(), static_cast<std::size_t>(chunkBytes));
			VHAL_CHECK(sent[0].data.size() == chunkBytes && std::memcmp(sent[0].data.data(), pattern.data(), chunkBytes) == 0);
		}

		ourNext += chunkBytes;
		VHAL_CHECK(!harness.Deliver(Segment(flagsAck, peerNext, ourNext, pattern, 65535U), reset));
		Result<uint32> read = harness.connection.Receive(received);
		VHAL_CHECK(read.IsOk());
		VHAL_CHECK_EQ(read.Value(), chunkBytes);
		VHAL_CHECK(std::memcmp(received.data(), pattern.data(), chunkBytes) == 0);

		peerNext += chunkBytes;
		std::vector<TcpConnectionTest::Taken> acks = harness.Take();
		VHAL_CHECK_EQ(acks.size(), 1U);
		if (acks.size() == 1U) {
			lastSequence = acks[0].header.sequence;
			lastAcknowledgment = acks[0].header.acknowledgment;
			VHAL_CHECK_EQ(lastAcknowledgment, peerNext);
		}
	}

	VHAL_CHECK_EQ(ourNext, 0x80007000U);
	VHAL_CHECK_EQ(peerNext, 0xC0008000U);
	VHAL_CHECK_EQ(lastSequence, 0x80007000U);
	VHAL_CHECK_EQ(lastAcknowledgment, 0xC0008000U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// RFC 9293 section 3.10.7.4, eighth step, and section 3.8.6.2.2: the window is the receive buffer, and a FIN whose sequence number is at or
// past the right edge of the window is outside it. The peer's ISS is 5000 and our ISS is 1000, so RCV.NXT is 5001 and the edge is 5001 +
// 2048 = 7049 with an empty ring. The peer sends 2048 bytes from 5001 with a FIN at 7049, the edge itself: the text fits, the FIN does not.
// The FIN is not taken, the connection stays established, and the ACK that is owed says 7049, the end of the text.
void FinAtRightEdgeIsOutsideWindow() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	std::vector<uint8> text(2048U, static_cast<uint8>('x'));
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(Segment(flagsFinAck, 5001U, 1001U, text, 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(!harness.connection.Status().peerClosed);

	std::vector<TcpConnectionTest::Taken> acks = harness.Take();
	VHAL_CHECK_EQ(acks.size(), 1U);
	if (acks.size() == 1U) {
		VHAL_CHECK_EQ(acks[0].header.acknowledgment, 7049U);
	}

	VHAL_CHECK(harness.Read(4096U).size() == 2048U);
}


// RFC 9293 section 3.7.4 (Nagle) and section 3.8.6.2.1, rule 2 with its bracket: small text waits while data is outstanding. "12345" is sent
// at once, since nothing is outstanding and it is pushed. "67" is 2 bytes, less than a segment and less than half the window, and 5 bytes
// are outstanding, so it waits. The ACK of 1006 clears the outstanding data, and "67" goes out as the next segment, at 1006, with PSH since
// it empties the ring.
void NagleHoldsSmallTextUntilAcknowledged() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write("12345").IsOk());
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.sequence, 1001U);
		VHAL_CHECK(TcpConnectionTest::TextOf(first[0]) == "12345");
		VHAL_CHECK_EQ(first[0].header.flags, flagsAckPush);
	}

	VHAL_CHECK(harness.Write("67").IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1006U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.sequence, 1006U);
		VHAL_CHECK(TcpConnectionTest::TextOf(second[0]) == "67");
		VHAL_CHECK_EQ(second[0].header.flags, flagsAckPush);
	}
}


// The same text with TCP_NODELAY (the noDelay setting, RFC 1122 section 4.2.3.4): rule 2 has no bracket, so "67" goes out at once while
// "12345" is still outstanding, as the segment at 1006.
void NoDelaySendsSmallTextAtOnce() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	TcpIp::TcpSocketSettings settings;
	settings.noDelay = true;
	Establish(harness, peer, 8192U, settings);

	VHAL_CHECK(harness.Write("12345").IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	VHAL_CHECK(harness.Write("67").IsOk());
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.sequence, 1006U);
		VHAL_CHECK(TcpConnectionTest::TextOf(second[0]) == "67");
	}
}


// RFC 9293 section 3.8.6.2.1, the sender's silly window avoidance with Fs = 1/2, and Max(SND.WND) = 8192 from the SYN,ACK. The peer's window
// falls to 100 with 2000 bytes waiting: min(D, U) = 100 is below a segment and below half of 8192, and nothing is outstanding, so nothing is
// sent. A window of 300 is the same. At 4096, min(D, U) = 2000 is a full segment of rule 1 and the congestion window of 2144 limits the
// send to three segments of 536 bytes: the fourth piece, 392 bytes, waits behind the 1608 that are outstanding (Nagle, rule 2).
void SenderSillyWindowRules() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 100U), reset));
	VHAL_CHECK(harness.Write(std::string(2000U, 'w')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 300U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 4096U), reset));
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 3U);
	if (sent.size() == 3U) {
		VHAL_CHECK_EQ(sent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(sent[0].data.size(), 536U);
		VHAL_CHECK_EQ(sent[1].header.sequence, 1537U);
		VHAL_CHECK_EQ(sent[1].data.size(), 536U);
		VHAL_CHECK_EQ(sent[2].header.sequence, 2073U);
		VHAL_CHECK_EQ(sent[2].data.size(), 536U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 2609U, "", 4096U), reset));
	std::vector<TcpConnectionTest::Taken> rest = harness.Take();
	VHAL_CHECK_EQ(rest.size(), 1U);
	if (rest.size() == 1U) {
		VHAL_CHECK_EQ(rest[0].header.sequence, 2609U);
		VHAL_CHECK_EQ(rest[0].data.size(), 392U);
		VHAL_CHECK_EQ(rest[0].header.flags, flagsAckPush);
	}
}


// RFC 9293 section 3.8.6.2.2, the receiver's silly window avoidance with Fr = 1/2 and a receive buffer of 2048 bytes, so the window moves
// in steps of min(1024, 1460) = 1024 bytes. The peer sends 1500 bytes: the ACK is delayed, and it carries the window 548, since the right
// edge 7049 stays where it was. When the application reads all 1500 bytes the window opens to 2048 from RCV.NXT 6501, which is a move of
// 1500 bytes, so an ACK is owed at once, with the window 2048.
void ReceiverWindowMovesInWholeSteps() {
	TcpConnectionTest::Harness harness(2048U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(1500U, 'r'), 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.now = 200U;
	std::vector<TcpConnectionTest::Taken> delayed = harness.Take();
	VHAL_CHECK_EQ(delayed.size(), 1U);
	if (delayed.size() == 1U) {
		VHAL_CHECK_EQ(delayed[0].header.acknowledgment, 6501U);
		VHAL_CHECK_EQ(delayed[0].header.window, 548U);
	}

	VHAL_CHECK(harness.Read(4096U).size() == 1500U);
	std::vector<TcpConnectionTest::Taken> update = harness.Take();
	VHAL_CHECK_EQ(update.size(), 1U);
	if (update.size() == 1U) {
		VHAL_CHECK_EQ(update[0].header.acknowledgment, 6501U);
		VHAL_CHECK_EQ(update[0].header.window, 2048U);
	}
}


// RFC 9293 section 3.8.6.3 (delayed ACK, at most 0.5 s, and an ACK for every second full segment) and RFC 5681 section 4.2. The ring has 4096
// bytes, so the edge is 5001 + 4096 = 9097. One 536-byte segment is acknowledged 200 ms after it arrived, not before. Two full segments of
// 1460 bytes after it make 2920 bytes that are not acknowledged, so the second one is acknowledged at once: the ACK says 8457 (5001 + 536 +
// 1460 + 1460).
void DelayedAcknowledgmentAtTwoFullSegments() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(536U, 'a'), 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 199U;
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	harness.now = 200U;
	std::vector<TcpConnectionTest::Taken> first = harness.Take();
	VHAL_CHECK_EQ(first.size(), 1U);
	if (first.size() == 1U) {
		VHAL_CHECK_EQ(first[0].header.acknowledgment, 5537U);
	}

	harness.now = 1000U;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5537U, 1001U, std::string(1460U, 'b'), 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 6997U, 1001U, std::string(1460U, 'c'), 8192U), reset));
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.acknowledgment, 8457U);
	}
}


// RFC 9293 section 3.10.7.4, seventh step: the part of a segment before RCV.NXT is cut, and the part past the window is cut too. The ring has
// 4096 bytes, so the edge is 9097. Segment 1 is 536 'A' bytes at 5001. Segment 2 starts at 5301, so its first 236 bytes (X) are old; its
// last 300 (B) are new. Segment 3 is 4000 'C' bytes at 5837, and only 9097 - 5837 = 3260 of them are inside the window. The application then
// reads 536 + 300 + 3260 = 4096 bytes: the X bytes are not among them, and an ACK for 9097 is due at once, since the text past the window
// was cut.
void OverlapCutAtBothEdges() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(536U, 'A'), 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5301U, 1001U, std::string(236U, 'X') + std::string(300U, 'B'), 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5837U, 1001U, std::string(4000U, 'C'), 8192U), reset));

	std::vector<TcpConnectionTest::Taken> acks = harness.Take();
	VHAL_CHECK_EQ(acks.size(), 1U);
	if (acks.size() == 1U) {
		VHAL_CHECK_EQ(acks[0].header.acknowledgment, 9097U);
		VHAL_CHECK_EQ(acks[0].header.window, 0U);
	}

	std::string expected = std::string(536U, 'A') + std::string(300U, 'B') + std::string(3260U, 'C');
	VHAL_CHECK(harness.Read(4096U) == expected);
}


// RFC 5681 section 4.2 and RFC 9293 section 3.8.6.3: a segment above a gap is not accepted, and one immediate duplicate ACK is owed for it.
// Segment A (5001, 536 bytes) is in order. B (6073), C (6609) and D (7145) are above the gap at 5537, so each owes a duplicate ACK of 5537:
// three of them go out at once, and A's delayed ACK is one of them. Then E (5537, 536 bytes) fills the gap, and its ACK is at once, for 6073.
// The ring has 4096 bytes, so the edge 9097 keeps D inside the window.
void GapGetsThreeDuplicatesThenFillIsAcknowledged() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(536U, 'A'), 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 6073U, 1001U, std::string(536U, 'B'), 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 6609U, 1001U, std::string(536U, 'C'), 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 7145U, 1001U, std::string(536U, 'D'), 8192U), reset));

	std::vector<TcpConnectionTest::Taken> duplicates = harness.Take();
	VHAL_CHECK_EQ(duplicates.size(), 3U);
	for (const TcpConnectionTest::Taken& duplicate : duplicates) {
		VHAL_CHECK_EQ(duplicate.header.acknowledgment, 5537U);
		VHAL_CHECK_EQ(duplicate.header.sequence, 1001U);
		VHAL_CHECK_EQ(duplicate.data.size(), 0U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5537U, 1001U, std::string(536U, 'E'), 8192U), reset));
	std::vector<TcpConnectionTest::Taken> filled = harness.Take();
	VHAL_CHECK_EQ(filled.size(), 1U);
	if (filled.size() == 1U) {
		VHAL_CHECK_EQ(filled[0].header.acknowledgment, 6073U);
	}
}


// RFC 5681 section 3.2 (fast retransmit): three duplicate ACKs make the sender resend the segment at SND.UNA at once, without a time-out.
// Four segments of 536 bytes are sent (1001, 1537, 2073, 2609). The peer repeats ACK 1001 with the same window. The first two duplicates
// send nothing new, since there is no more data. The third starts the retransmission of 536 bytes at 1001.
void ThreeDuplicateAcknowledgmentsRetransmitTheHead() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(2144U, 'f')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 4U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U), reset));

	std::vector<TcpConnectionTest::Taken> resent = harness.Take();
	VHAL_CHECK_EQ(resent.size(), 1U);
	if (resent.size() == 1U) {
		VHAL_CHECK_EQ(resent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(resent[0].data.size(), 536U);
		VHAL_CHECK(resent[0].retransmission);
	}
}


// RFC 6298 section 5.4 and 5.5 and RFC 5681 section 3.1: a time-out at 1000 ms sends again from SND.UNA with a window of one segment. The
// segment at 1001 is resent with 536 bytes. The ACK of 1537 at 1100 ms grows the window to 1072 (slow start, ssthresh 1072), and the segment
// at 1537 is sent again, as a retransmission, since 2073 is the highest byte sent.
void TimeOutSendsFromSndUnaAgain() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1072U, 'k')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);

	harness.now = 1000U;
	std::vector<TcpConnectionTest::Taken> timedOut = harness.Take();
	VHAL_CHECK_EQ(timedOut.size(), 1U);
	if (timedOut.size() == 1U) {
		VHAL_CHECK_EQ(timedOut[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(timedOut[0].data.size(), 536U);
		VHAL_CHECK(timedOut[0].retransmission);
	}

	harness.now = 1100U;
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1537U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> again = harness.Take();
	VHAL_CHECK_EQ(again.size(), 1U);
	if (again.size() == 1U) {
		VHAL_CHECK_EQ(again[0].header.sequence, 1537U);
		VHAL_CHECK_EQ(again[0].data.size(), 536U);
		VHAL_CHECK(again[0].retransmission);
	}
}


// RFC 9293 section 3.8.6.2 and MUST-34 and SHLD-15: the peer's window may shrink below what is outstanding. With 536 bytes outstanding above
// SND.UNA 1537 (the segment at 1537, sent after 1001), the window of 100 gives a usable window U = 1537 + 100 - 2073 < 0. Nothing new is
// sent, even with 500 bytes waiting.
void WindowShrinkBelowSentSendsNothingNew() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(1072U, 's')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 2U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1537U, "", 100U), reset));
	VHAL_CHECK(harness.Write(std::string(500U, 't')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 9293 section 3.8.6.1 and 3.8.6.2.2: both sides have a full ring. Our side has 2048 bytes to send and the peer's window is zero. The
// peer sends 2048 bytes to us, and our ring is full, so our window is zero too. When the application reads our ring, the window opens to
// 2048 and an ACK is owed, and the peer's window update lets our data go on. Nothing waits for ever: the first three segments, 1608
// bytes, go out, and the last 440 bytes wait behind them under Nagle.
void BothRingsFullGoOnWhenOneSideReads() {
	TcpConnectionTest::Harness harness(2048U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 0U);

	VHAL_CHECK(harness.Write(std::string(2048U, 'x')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(2048U, 'y'), 0U), reset));
	harness.now = 200U;
	std::vector<TcpConnectionTest::Taken> full = harness.Take();
	VHAL_CHECK_EQ(full.size(), 1U);
	if (full.size() == 1U) {
		VHAL_CHECK_EQ(full[0].header.acknowledgment, 7049U);
		VHAL_CHECK_EQ(full[0].header.window, 0U);
	}

	VHAL_CHECK(harness.Read(4096U) == std::string(2048U, 'y'));
	std::vector<TcpConnectionTest::Taken> update = harness.Take();
	VHAL_CHECK_EQ(update.size(), 1U);
	if (update.size() == 1U) {
		VHAL_CHECK_EQ(update[0].header.window, 2048U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 7049U, 1001U, "", 2048U), reset));
	std::vector<TcpConnectionTest::Taken> goesOn = harness.Take();
	VHAL_CHECK_EQ(goesOn.size(), 3U);
	std::size_t total = 0U;
	for (const TcpConnectionTest::Taken& segment : goesOn) {
		total += segment.data.size();
	}

	VHAL_CHECK_EQ(total, 1608U);
}


// RFC 9293 section 3.10.4 and 3.8.6.1: the FIN follows the queued text and rides on the last segment, with PSH since it empties the ring. A
// FIN with no text does not wait for the window: with the peer's window at zero, the FIN goes out alone, at 1001, with length 0.
void FinRidesOnTheLastTextAndAloneWithZeroWindow() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(100U, 'q')).IsOk());
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	std::vector<TcpConnectionTest::Taken> last = harness.Take();
	VHAL_CHECK_EQ(last.size(), 1U);
	if (last.size() == 1U) {
		VHAL_CHECK_EQ(last[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(last[0].data.size(), 100U);
		VHAL_CHECK_EQ(last[0].header.flags, flagsAckPushFin);
	}

	TcpConnectionTest::Harness other;
	TcpConnectionTest::Peer otherPeer;
	Establish(other, otherPeer);
	TcpSegment reset;
	VHAL_CHECK(!other.Deliver(otherPeer.Segment(flagsAck, 5001U, 1001U, "", 0U), reset));
	VHAL_CHECK(other.connection.ShutdownSend() == ResultStatus::ok);
	std::vector<TcpConnectionTest::Taken> alone = other.Take();
	VHAL_CHECK_EQ(alone.size(), 1U);
	if (alone.size() == 1U) {
		VHAL_CHECK_EQ(alone[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(alone[0].data.size(), 0U);
		VHAL_CHECK_EQ(alone[0].header.flags, flagsFinAck);
	}
}



// Moves the segments that from takes to to, delivering each at the clock of to. A reset that to answers is delivered back to from.
void Exchange(TcpConnectionTest::Harness& from, TcpConnectionTest::Harness& to) {
	std::vector<TcpConnectionTest::Taken> taken = from.Take();
	for (const TcpConnectionTest::Taken& item : taken) {
		TcpSegment segment = item.header;
		segment.data = std::span<const uint8>(item.data);
		TcpSegment reset;
		if (to.Deliver(segment, reset)) {
			TcpSegment unused;
			from.Deliver(reset, unused);
		}
	}
}


// Both connections move on one clock: 10 ms per pass, then the segments of each side go to the other.
void Pump(TcpConnectionTest::Harness& first, TcpConnectionTest::Harness& second, uint32 passes) {
	for (uint32 pass = 0U; pass < passes; pass++) {
		first.now += 10U;
		second.now = first.now;
		Exchange(first, second);
		Exchange(second, first);
	}
}


// RFC 9293 section 3.10.7.4, first step, the special allowance for a zero window: a segment with SEG.SEQ = RCV.NXT is processed for its ACK
// even when RCV.WND is zero, and its text is dropped. Our ISS is 1000, the peer's 5000, and both are established. We send 100 bytes, which are
// in flight at 1001 to 1100. The peer sends 2048 bytes at 5001, which fill our receive ring, so RCV.NXT is 7049 and RCV.WND is zero. Then it
// sends 10 bytes at 7049, acknowledging our first 50 bytes (ACK 1051). The ACK is processed: 50 bytes leave the send ring, so writable is
// 2048 - 50 = 1998 (it was 2048 - 100 = 1948). The text is dropped, so readable stays 2048, and an ACK is owed (a Take gives it with ACK 7049).
void ZeroWindowProcessesAcknowledgmentAtRcvNxt() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(100U, 'o')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(2048U, 'i'), 8192U), reset));
	VHAL_CHECK_EQ(harness.connection.Status().readable, 2048U);
	VHAL_CHECK_EQ(harness.connection.Status().writable, 1948U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 7049U, 1051U, "0123456789", 8192U), reset));
	VHAL_CHECK_EQ(harness.connection.Status().writable, 1998U);
	VHAL_CHECK_EQ(harness.connection.Status().readable, 2048U);

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	if (taken.size() == 1U) {
		VHAL_CHECK_EQ(taken[0].data.size(), 0U);
		VHAL_CHECK_EQ(taken[0].header.acknowledgment, 7049U);
		VHAL_CHECK_EQ(taken[0].header.window, 0U);
	}
}


// RFC 9293 sections 3.8.6.2 and 3.10.7.4: both sides open at once (the simultaneous open of section 3.4 and 3.10.7.3), so the two connections
// can be joined in one process. Each side writes 2048 bytes, the size of the other side's ring, and neither reads: both receive rings are
// full and both windows are zero, with every byte acknowledged. Then one side reads 1000 bytes, and the other side reads all it has. Both
// streams finish: each side gets 2048 bytes of the other one's pattern, and nothing is lost.
void BothFullRingsGoOnWhenOneSideReads() {
	TcpConnectionTest::Harness first;
	TcpConnectionTest::Harness second;
	first.Open(1000U);
	second.Open(5000U, TcpIp::TcpSocketSettings(), TcpConnectionTest::peerEndpoint, TcpConnectionTest::ourEndpoint);
	Pump(first, second, 4U);
	VHAL_CHECK(first.connection.State() == TcpState::established);
	VHAL_CHECK(second.connection.State() == TcpState::established);

	std::string firstText(2048U, 'a');
	std::string secondText(2048U, 'b');
	VHAL_CHECK(first.Write(firstText).IsOk());
	VHAL_CHECK(second.Write(secondText).IsOk());
	Pump(first, second, 400U);
	VHAL_CHECK_EQ(first.connection.Status().readable, 2048U);
	VHAL_CHECK_EQ(second.connection.Status().readable, 2048U);
	VHAL_CHECK_EQ(first.connection.Status().writable, 2048U);
	VHAL_CHECK_EQ(second.connection.Status().writable, 2048U);

	std::string firstGot = first.Read(1000U);
	Pump(first, second, 400U);
	std::string secondGot = second.Read(2048U);
	Pump(first, second, 400U);
	firstGot += first.Read(2048U);
	secondGot += second.Read(2048U);
	Pump(first, second, 400U);
	firstGot += first.Read(2048U);
	secondGot += second.Read(2048U);

	VHAL_CHECK_EQ(firstGot.size(), 2048U);
	VHAL_CHECK(firstGot == secondText);
	VHAL_CHECK_EQ(secondGot.size(), 2048U);
	VHAL_CHECK(secondGot == firstText);
}


// RFC 9293 section 3.8.6.2.2 with Fr = 1/2 (the threshold is min(RCV.BUFF / 2, our segment size, here 1460 = 1024 with a ring of 2048)).
// The window edge stays fixed while the application reads a byte at a time: after the peer's 2048 bytes the ring is full and the edge is
// RCV.NXT. Reading 500 bytes opens nothing: a 1-byte probe at RCV.NXT (answered with its window) shows zero. Reading to 1023 bytes sends
// nothing. The 1024th byte moves the edge by 1024, so exactly one window update goes with window 1024, and the answer to a probe in between
// has shown 0, not the growing free space.
void ReceiverWindowWaitsForAHalfBuffer() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(2048U, 'r'), 8192U), reset));
	harness.now = 200U;
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	for (uint32 read = 1U; read <= 1023U; read++) {
		VHAL_CHECK_EQ(harness.Read(1U).size(), 1U);
		if (read == 500U) {
			VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 7049U, 1001U, "p", 8192U), reset));
			std::vector<TcpConnectionTest::Taken> probe = harness.Take();
			VHAL_CHECK_EQ(probe.size(), 1U);
			if (probe.size() == 1U) {
				VHAL_CHECK_EQ(probe[0].header.window, 0U);
			}
		}

		VHAL_CHECK_EQ(harness.Take().size(), 0U);
	}

	VHAL_CHECK_EQ(harness.Read(1U).size(), 1U);
	std::vector<TcpConnectionTest::Taken> update = harness.Take();
	VHAL_CHECK_EQ(update.size(), 1U);
	if (update.size() == 1U) {
		VHAL_CHECK_EQ(update[0].header.acknowledgment, 7049U);
		VHAL_CHECK_EQ(update[0].header.window, 1024U);
	}
}


// RFC 9293 section 3.8.6.2.2: no window update is owed after the peer's FIN, since the peer sends nothing more. The peer sends 2000 bytes and a
// FIN at 5001 (the FIN is inside the window, the edge is 7049). The ACK of the FIN is taken, then the application reads all 2000 bytes, which
// would grow the window by 2000, and a Take gives no segment.
void NoWindowUpdateAfterPeerFin() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(flagsAck | TcpSegment::flagFin), 5001U, 1001U, std::string(2000U, 'f'), 8192U), reset));
	VHAL_CHECK(harness.connection.Status().peerClosed);
	VHAL_CHECK_EQ(harness.Take().size(), 1U);
	VHAL_CHECK_EQ(harness.Read(2000U).size(), 2000U);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 9293 section 3.7.1: the send segment size is the peer's MSS option, but never more than what our link and transmit buffer can take. Our
// limit is 1460 by default (TcpLimits::maximumSendSegmentBytes). A peer that offers 9000 gets segments of 1460: with the initial window of
// 4 * 1460 = 5840, 3000 bytes go out as 1460, 1460, and the last 80 wait for the Nagle rule (nothing is acknowledged). With a limit of 536, the
// peer's 1460 gives segments of 536. A peer that offers 10 gets the floor of 64, and the initial window of 4 * 64 = 256 holds four of them.
void PeerSegmentSizeIsCappedByOurLimit() {
	{
		TcpConnectionTest::Harness harness(4096U);
		TcpConnectionTest::Peer peer;
		harness.Open(1000U);
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U, 9000U), reset));
		harness.Take();
		VHAL_CHECK(harness.Write(std::string(3000U, 'c')).IsOk());
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		VHAL_CHECK_EQ(out.size(), 2U);
		if (out.size() == 2U) {
			VHAL_CHECK_EQ(out[0].data.size(), 1460U);
			VHAL_CHECK_EQ(out[1].data.size(), 1460U);
			VHAL_CHECK_EQ(out[1].header.sequence, 2461U);
		}
	}

	{
		TcpConnectionTest::Harness harness(4096U);
		TcpConnectionTest::Peer peer;
		harness.limits.maximumSendSegmentBytes = 536U;
		harness.Open(1000U);
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U, 1460U), reset));
		harness.Take();
		VHAL_CHECK(harness.Write(std::string(3000U, 'c')).IsOk());
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		VHAL_CHECK_EQ(out.size(), 4U);
		if (out.size() >= 1U) {
			VHAL_CHECK_EQ(out[0].data.size(), 536U);
		}
	}

	{
		TcpConnectionTest::Harness harness(4096U);
		TcpConnectionTest::Peer peer;
		harness.Open(1000U);
		harness.Take();
		TcpSegment reset;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U, 10U), reset));
		harness.Take();
		VHAL_CHECK(harness.Write(std::string(3000U, 'c')).IsOk());
		std::vector<TcpConnectionTest::Taken> out = harness.Take();
		VHAL_CHECK_EQ(out.size(), 4U);
		if (out.size() >= 1U) {
			VHAL_CHECK_EQ(out[0].data.size(), 64U);
		}
	}
}


// RFC 9293 section 3.8.6.2.1 applied to the FIN (section 3.10.4 puts the FIN after the queued SENDs): a FIN alone is held by the window like text,
// unless nothing lies before it. Our ISS is 1000 and the peer's 5000. We send 500 bytes (1001 to 1500) and close: the FIN has its place at 1501.
// The peer acknowledges 100 bytes with a window of zero: SND.UNA is 1101 and the FIN at 1501 is past SND.UNA + 0, so it is held, and the Take
// gives nothing. When the peer acknowledges all 500 bytes with a window of 8192, SND.UNA is 1501, the place of the FIN: the FIN goes alone.
void FinHeldByTheWindowAlone() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(500U, 'h')).IsOk());
	std::vector<TcpConnectionTest::Taken> text = harness.Take();
	VHAL_CHECK_EQ(text.size(), 1U);
	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1101U, "", 0U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1501U, "", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> fin = harness.Take();
	VHAL_CHECK_EQ(fin.size(), 1U);
	if (fin.size() == 1U) {
		VHAL_CHECK_EQ(fin[0].header.sequence, 1501U);
		VHAL_CHECK(fin[0].header.Has(TcpSegment::flagFin));
		VHAL_CHECK_EQ(fin[0].data.size(), 0U);
	}
}


// RFC 9293 section 3.10.2: SEND queues the data in the send ring of 2048 bytes, so 2048 bytes are accepted and a further byte gets busy. After
// ShutdownSend the call returns connectionClosed.
void SendIsBusyWhenTheRingIsFullAndClosedAfterShutdown() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	Result<uint32> filled = harness.Write(std::string(2048U, 'a'));
	VHAL_CHECK(filled.IsOk());
	VHAL_CHECK_EQ(filled.Value(), 2048U);

	Result<uint32> full = harness.Write("b");
	VHAL_CHECK(full.IsErr());
	VHAL_CHECK(full.Error() == ResultStatus::busy);

	VHAL_CHECK(harness.connection.ShutdownSend() == ResultStatus::ok);
	Result<uint32> closed = harness.Write("c");
	VHAL_CHECK(closed.IsErr());
	VHAL_CHECK(closed.Error() == ResultStatus::connectionClosed);
}


// RFC 9293 section 3.10.3: RECEIVE returns the bytes in the receive ring first, also after a reset, and then the stored error. With nothing yet it
// returns timeout. The peer sends "hello" at SEQ 5001, so RCV.NXT is 5006, and a RST at 5006 resets the connection with connectionReset.
void ReceiveGivesTheBytesThenTheStoredError() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	std::vector<uint8> buffer(16U);
	Result<uint32> nothing = harness.connection.Receive(buffer);
	VHAL_CHECK(nothing.IsErr());
	VHAL_CHECK(nothing.Error() == ResultStatus::timeout);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "hello", 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(TcpSegment::flagReset, 5006U, 0U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closed);

	Result<uint32> first = harness.connection.Receive(buffer);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value(), 5U);
	VHAL_CHECK(std::string(buffer.begin(), buffer.begin() + 5) == std::string("hello"));

	Result<uint32> second = harness.connection.Receive(buffer);
	VHAL_CHECK(second.IsErr());
	VHAL_CHECK(second.Error() == ResultStatus::connectionReset);
}


// RFC 9293 section 3.10.3: after the peer's FIN the bytes come first, then connectionClosed, and on every later call too. The peer sends "hi" and
// its FIN at SEQ 5001, so the FIN takes SEQ 5003 and RCV.NXT is 5004.
void ReceiveGivesConnectionClosedAfterThePeersFin() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	std::vector<uint8> buffer(16U);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, "hi", 8192U), reset));

	Result<uint32> first = harness.connection.Receive(buffer);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK_EQ(first.Value(), 2U);

	Result<uint32> second = harness.connection.Receive(buffer);
	VHAL_CHECK(second.IsErr());
	VHAL_CHECK(second.Error() == ResultStatus::connectionClosed);

	Result<uint32> third = harness.connection.Receive(buffer);
	VHAL_CHECK(third.IsErr());
	VHAL_CHECK(third.Error() == ResultStatus::connectionClosed);
}


// RFC 9293 section 3.10.2 and the failure of the link: Fail closes the connection at once, with nothing sent, and keeps its error. A second
// failure does not replace the first one, and SEND returns the stored error.
void FailClosesAtOnceAndKeepsTheFirstError() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	harness.connection.Fail(ResultStatus::connectionRefused);
	VHAL_CHECK(harness.connection.State() == TcpState::closed);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(harness.Take().size(), 0U);

	harness.connection.Fail(ResultStatus::connectionReset);
	VHAL_CHECK(harness.connection.Status().error == ResultStatus::connectionRefused);

	Result<uint32> written = harness.Write("x");
	VHAL_CHECK(written.IsErr());
	VHAL_CHECK(written.Error() == ResultStatus::connectionRefused);
}


// RFC 5681 section 2, condition a: a duplicate ACK needs outstanding data. With nothing sent, three ACKs of SND.UNA (1001) are not duplicates, so
// nothing is retransmitted, and an ACK without text that owes nothing sends nothing.
void DuplicateNeedsOutstandingData() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	for (int count = 0; count < 3; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U), reset));
	}

	VHAL_CHECK_EQ(harness.Take().size(), 0U);
}


// RFC 5681 section 2, condition b: the ACK carries no data. The 536 bytes written are sent and outstanding. Three ACKs of SND.UNA that carry one
// byte each are not duplicates: their bytes are received in order, and no segment of the answer is a retransmission.
void DuplicateNeedsAnAckWithoutData() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'f')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "a", 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5002U, 1001U, "b", 8192U), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5003U, 1001U, "c", 8192U), reset));

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	for (const TcpConnectionTest::Taken& item : taken) {
		VHAL_CHECK(!item.retransmission);
	}
}


// RFC 5681 section 2, condition e: the window must equal the window of the last ACK. Establish set the last window to 8192. The first ACK of
// SND.UNA advertises 8000, a change, so it is not a duplicate and it sets the last window to 8000. The next two are duplicates 1 and 2, and
// the fourth ACK is duplicate 3, which retransmits the head at 1001.
void DuplicateNeedsTheWindowOfTheLastAck() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'f')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	for (int count = 0; count < 3; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8000U), reset));
	}

	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8000U), reset));

	std::vector<TcpConnectionTest::Taken> resent = harness.Take();
	VHAL_CHECK_EQ(resent.size(), 1U);
	if (resent.size() == 1U) {
		VHAL_CHECK_EQ(resent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(resent[0].data.size(), 536U);
		VHAL_CHECK(resent[0].retransmission);
	}
}


// RFC 5681 section 2, condition c: neither SYN nor FIN is set in a duplicate. Three ACKs of SND.UNA that carry a FIN at SEQ 5003, past RCV.NXT
// 5001, are not duplicates, so nothing is retransmitted. The FIN lies past a gap and is not taken, and the connection stays established.
void DuplicateNeedsNoFin() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(536U, 'f')).IsOk());
	VHAL_CHECK_EQ(harness.Take().size(), 1U);

	TcpSegment reset;
	for (int count = 0; count < 3; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5003U, 1001U, "", 8192U), reset));
	}

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	for (const TcpConnectionTest::Taken& item : taken) {
		VHAL_CHECK(!item.retransmission);
	}

	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(!harness.connection.Status().peerClosed);
}


// RFC 5681 section 4.2: each segment that arrives past a gap is answered at once with a duplicate ACK. The count of the answers owed is kept in one
// byte and stops at 255. 300 one-byte segments at SEQ 5002, past the gap at 5001, owe 255 duplicates. The segment at 5001 fills the gap, the count
// is then zero, and exactly one ACK is owed, for RCV.NXT 5002.
void GapDuplicatesStopAt255AndEndWhenTheGapFills() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	for (int count = 0; count < 300; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5002U, 1001U, "g", 8192U), reset));
	}

	uint32 duplicates = 0U;
	for (int round = 0; round < 8; round++) {
		duplicates += static_cast<uint32>(harness.Take().size());
	}

	VHAL_CHECK_EQ(duplicates, 255U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "f", 8192U), reset));
	std::vector<TcpConnectionTest::Taken> filled = harness.Take();
	VHAL_CHECK_EQ(filled.size(), 1U);
	if (filled.size() == 1U) {
		VHAL_CHECK_EQ(filled[0].header.acknowledgment, 5002U);
	}
}


// RFC 9293 section 3.10.7.4, seventh and eighth steps: the text that the window cuts is taken up to the right edge, and a FIN behind the cut is not
// taken, since not all text before it was taken. The receive ring holds 2048 bytes, so the edge is 7049. The peer sends 2100 bytes from 5001 with a
// FIN, which lies at 7101, past the edge. 2048 bytes are taken, the FIN is not, the connection stays established, and the ACK of 7049 is owed at once.
void FinAfterTextCutByTheWindowIsNotTaken() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	std::string text(2100U, 'z');
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsFinAck, 5001U, 1001U, text, 8192U), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(!harness.connection.Status().peerClosed);

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	if (taken.size() == 1U) {
		VHAL_CHECK_EQ(taken[0].header.acknowledgment, 7049U);
		VHAL_CHECK_EQ(taken[0].header.window, 0U);
	}

	VHAL_CHECK_EQ(harness.Read(4096U).size(), static_cast<std::size_t>(2048U));
}


// RFC 9293 section 3.7.1: the MSS option is read from the SYN only. A data segment of the peer with an option of 200 does not change the send
// segment size, which is the default of 536, since the SYN,ACK has no option. 600 bytes written go out as one segment of 536 bytes, and the 64
// bytes behind it wait under the Nagle rule while the 536 bytes are outstanding.
void MssIsReadFromTheSynOnly() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U, 200U), reset));
	VHAL_CHECK(harness.Write(std::string(600U, 'm')).IsOk());

	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	if (taken.size() == 1U) {
		VHAL_CHECK_EQ(taken[0].data.size(), 536U);
	}
}


// RFC 9293 section 3.7.1 with the limit of our own send segment size: with a limit of 200 bytes and no MSS option from
// the peer, the default of 536 is capped to 200. 300 bytes written go out as one segment of 200 bytes at SEQ 1001, and the remaining 100 wait under
// the Nagle rule while the 200 bytes are outstanding.
void OwnLimitCapsTheDefaultSegmentSize() {
	TcpConnectionTest::Harness harness;
	harness.limits.maximumSendSegmentBytes = 200U;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write(std::string(300U, 'o')).IsOk());
	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), 1U);
	if (taken.size() == 1U) {
		VHAL_CHECK_EQ(taken[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(taken[0].data.size(), 200U);
	}
}


}


// RFC 5681 section 4.2: a receiver SHOULD send an immediate duplicate ACK when a data segment arrives above a gap, and the peer counts it only
// when it carries no data (section 2, condition b). So the duplicate ACK goes out before our own text, which the window allows at once. The
// peer's segment at 5010 with "xyz" is above the gap at RCV.NXT 5001. The first segment out is the pure ACK with acknowledgment 5001 and no
// data, and the second one is our "hello" from 1001.
void GapDuplicateAcknowledgmentGoesBeforeOwnText() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	VHAL_CHECK(harness.Write("hello").IsOk());
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5010U, 1001U, "xyz", 8192U), reset));

	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 2U);
	if (sent.size() == 2U) {
		VHAL_CHECK_EQ(sent[0].data.size(), 0U);
		VHAL_CHECK_EQ(sent[0].header.flags, flagsAck);
		VHAL_CHECK_EQ(sent[0].header.acknowledgment, 5001U);
		VHAL_CHECK_EQ(sent[1].header.sequence, 1001U);
		VHAL_CHECK(TextOf(sent[1]) == std::string("hello"));
	}
}


// RFC 9293 section 3.10.7.4, first step, table 6: with RCV.WND greater than zero, a segment is acceptable only when its first byte or its last
// byte lies before RCV.NXT + RCV.WND. The window is 2048 bytes from RCV.NXT 5001, so the edge is 7049. The peer's 2050 bytes from 5000 end at
// 7049, which is the first byte past the window: the segment is not acceptable. Its text is dropped and an ACK of 5001 is answered.
void SegmentLastByteOnTheWindowEdgeIsOutside() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5000U, 1001U, std::string(2050U, 'e'), 8192U), reset));
	std::vector<TcpConnectionTest::Taken> ack = harness.Take();
	VHAL_CHECK_EQ(ack.size(), 1U);
	if (ack.size() == 1U) {
		VHAL_CHECK_EQ(ack[0].header.acknowledgment, 5001U);
		VHAL_CHECK_EQ(ack[0].data.size(), 0U);
	}

	VHAL_CHECK(harness.Read(4096U).empty());
}


// RFC 9293 section 3.8.6.2.1, rule 3: the text goes when at least Fs times Max(SND.WND) fits, with Fs = 1/2. The window is 800 at the SYN,ACK, so
// Max(SND.WND) is 800, and then it falls to 400. The 2000 queued bytes are more than the window, nothing is outstanding, and the 400 bytes are
// half of 800: so one segment of 400 goes out. Rule 1 does not apply, since 400 is below the segment size of 536.
void SenderRuleThreeCountsHalfTheLargestWindow() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer, 800U);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 400U), reset));
	VHAL_CHECK(harness.Write(std::string(2000U, 'h')).IsOk());

	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 1U);
	if (sent.size() == 1U) {
		VHAL_CHECK_EQ(sent[0].header.sequence, 1001U);
		VHAL_CHECK_EQ(sent[0].data.size(), 400U);
	}
}


// RFC 9293 section 3.8.6.3 and RFC 5681 section 4.2: an ACK for every second segment with text, whatever its size. Our MSS is 536, so the peer
// sends four segments of 512 bytes, which fill the ring of 2048 bytes. The first one waits for the delayed ACK; the second one is acknowledged
// at once (5513 + 512 = 6025, the window 1024). The third waits, and the fourth is acknowledged at once with the ring full (7049, window 0).
// The first read of 600 bytes opens the window by 600 bytes, which is over min(half the ring, 536), so an ACK with the window 600 is owed at once.
void ReceiverAcknowledgesEverySecondSegmentWithText() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	harness.Open(1000U, TcpIp::TcpSocketSettings(), TcpConnectionTest::ourEndpoint, TcpConnectionTest::peerEndpoint, 536U);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsSynAck, 5000U, 1001U, "", 8192U), reset));
	harness.Take();

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, std::string(512U, 'a'), 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5513U, 1001U, std::string(512U, 'b'), 8192U), reset));
	std::vector<TcpConnectionTest::Taken> second = harness.Take();
	VHAL_CHECK_EQ(second.size(), 1U);
	if (second.size() == 1U) {
		VHAL_CHECK_EQ(second[0].header.acknowledgment, 6025U);
		VHAL_CHECK_EQ(second[0].header.window, 1024U);
	}

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 6025U, 1001U, std::string(512U, 'c'), 8192U), reset));
	VHAL_CHECK_EQ(harness.Take().size(), 0U);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 6537U, 1001U, std::string(512U, 'd'), 8192U), reset));
	std::vector<TcpConnectionTest::Taken> full = harness.Take();
	VHAL_CHECK_EQ(full.size(), 1U);
	if (full.size() == 1U) {
		VHAL_CHECK_EQ(full[0].header.acknowledgment, 7049U);
		VHAL_CHECK_EQ(full[0].header.window, 0U);
	}

	VHAL_CHECK_EQ(harness.Read(600U).size(), 600U);
	std::vector<TcpConnectionTest::Taken> update = harness.Take();
	VHAL_CHECK_EQ(update.size(), 1U);
	if (update.size() == 1U) {
		VHAL_CHECK_EQ(update[0].header.window, 600U);
		VHAL_CHECK_EQ(update[0].header.acknowledgment, 7049U);
	}
}


// RFC 5681 section 2, condition (a): a duplicate ACK needs outstanding data. Nothing is outstanding here, so three ACKs of SND.UNA with the same
// window start no recovery. The next text then goes out in the initial window of 2144 bytes (four segments of 536), not in the window of a
// recovery (2680 bytes, five segments).
void ThreeAcksWithNothingOutstandingStartNoRecovery() {
	TcpConnectionTest::Harness harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	for (int count = 0; count < 3; count++) {
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5001U, 1001U, "", 8192U), reset));
	}

	VHAL_CHECK(harness.Write(std::string(4000U, 'n')).IsOk());
	std::vector<TcpConnectionTest::Taken> sent = harness.Take();
	VHAL_CHECK_EQ(sent.size(), 4U);
	std::size_t total = 0U;
	for (const TcpConnectionTest::Taken& item : sent) {
		total += item.data.size();
	}

	VHAL_CHECK_EQ(total, 2144U);
}


// A send of more bytes than the ring holds takes what fits, 65535 bytes of a 65535-byte ring, and refuses the rest. The count is a 16-bit
// quantity inside the ring, so it must not wrap at 65536, and the ring is then full (writable is 0).
void SendOfMoreThanTheRingTakesWhatFits() {
	TcpConnectionTest::Harness harness(65535U);
	harness.Open(1000U);
	Result<uint32> accepted = harness.Write(std::string(70000U, 'x'));
	VHAL_CHECK(accepted.IsOk());
	VHAL_CHECK_EQ(accepted.Value(), 65535U);
	VHAL_CHECK_EQ(harness.connection.Status().writable, 0U);
}


// A sender with a send ring of 2048 bytes writes 10240 bytes to a peer whose ring holds 16384 bytes, and the peer's application reads nothing
// meanwhile, so the peer's window never closes. The sender's segments are at most half the ring, 1024 bytes (the interface gives that limit),
// so two full segments fit in the ring. The ring is drained when the peer has acknowledged the last byte. With Nagle on or off, the drain takes
// a few round trips of the 10 ms clock of Pump, not the delayed ACK time of 200 ms (RFC 9293 section 3.8.6.3, RFC 5681 section 4.2).
void SmallSendRingDoesNotWaitForDelayedAck(bool noDelay) {
	TcpConnectionTest::Harness sender(2048U);
	TcpConnectionTest::Harness receiver(16384U);
	sender.limits.maximumSendSegmentBytes = 1024U;
	TcpIp::TcpSocketSettings senderSettings;
	senderSettings.noDelay = noDelay;
	sender.Open(1000U, senderSettings);
	receiver.Open(5000U, TcpIp::TcpSocketSettings(), TcpConnectionTest::peerEndpoint, TcpConnectionTest::ourEndpoint);
	Pump(sender, receiver, 3U);
	VHAL_CHECK(sender.connection.State() == TcpState::established);
	VHAL_CHECK(receiver.connection.State() == TcpState::established);

	const std::string text(10240U, 'w');
	std::size_t written = 0U;
	for (uint32 pass = 0U; written < text.size() && pass < 1000U; pass++) {
		Result<uint32> accepted = sender.Write(std::string_view(text).substr(written));
		if (accepted.IsOk()) {
			written += accepted.Value();
		}

		Pump(sender, receiver, 1U);
	}

	VHAL_CHECK_EQ(written, text.size());
	for (uint32 pass = 0U; sender.connection.Status().writable < TcpConnectionTest::ringBytes && pass < 1000U; pass++) {
		Pump(sender, receiver, 1U);
	}

	VHAL_CHECK_EQ(sender.connection.Status().writable, TcpConnectionTest::ringBytes);
	VHAL_CHECK(sender.now < 100U);
	VHAL_CHECK(receiver.Read(16384U) == text);
}


// A lowered send segment size has a floor of 64 bytes (TcpConnection::LowerSegmentSize, the minimum of RFC 9293 section 3.7.1 that the class
// keeps): the request for 10 bytes sends 64-byte segments.
void LoweredSegmentSizeHasTheFloorOf64() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	harness.connection.LowerSegmentSize(10U);
	VHAL_CHECK(harness.Write(std::string(300U, 'x')).IsOk());
	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK(taken.size() >= 1U);
	VHAL_CHECK_EQ(taken[0].data.size(), 64U);
}


// The window update of RFC 9293 section 3.10.7.4 with SND.WL2 at the handshake: the SYN,ACK sets SND.WL1 to the peer's ISS and SND.WL2 to our
// acknowledgment, 1001. A segment with the peer's ISS as its sequence number, which overlaps RCV.NXT by one byte and acknowledges 1001 with
// window 0, updates the send window, so no data is sent after it. Without that update the send window would still be 8192 and 600 bytes would go.
void WindowUpdateAtTheSynSequenceUsesTheHandshakeAcknowledgment() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAck, 5000U, 1001U, "ab", 0U), reset));
	static_cast<void>(harness.Take());

	VHAL_CHECK(harness.Write(std::string(600U, 'x')).IsOk());
	std::size_t sentData = 0U;
	for (const TcpConnectionTest::Taken& item : harness.Take()) {
		sentData += item.data.size();
	}

	VHAL_CHECK_EQ(sentData, 0U);
}


// A lowered segment size scales the congestion window with it (TcpCongestion::SegmentSizeChanged, RFC 5681 section 3.1): the initial window of
// four segments of 536 bytes, 2144 bytes, becomes four segments of 64 bytes, 256 bytes, so a burst of 1000 bytes sends 256 bytes and waits.
void LoweredSegmentSizeScalesTheCongestionWindow() {
	TcpConnectionTest::Harness harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);

	harness.connection.LowerSegmentSize(64U);
	VHAL_CHECK(harness.Write(std::string(1000U, 'x')).IsOk());
	std::size_t sentData = 0U;
	for (const TcpConnectionTest::Taken& item : harness.Take()) {
		sentData += item.data.size();
	}

	VHAL_CHECK_EQ(sentData, 256U);
}


int main() {
	LoweredSegmentSizeScalesTheCongestionWindow();
	LoweredSegmentSizeHasTheFloorOf64();
	WindowUpdateAtTheSynSequenceUsesTheHandshakeAcknowledgment();
	SendOfMoreThanTheRingTakesWhatFits();
	SegmentLastByteOnTheWindowEdgeIsOutside();
	SenderRuleThreeCountsHalfTheLargestWindow();
	ReceiverAcknowledgesEverySecondSegmentWithText();
	ThreeAcksWithNothingOutstandingStartNoRecovery();
	GapDuplicateAcknowledgmentGoesBeforeOwnText();
	SendIsBusyWhenTheRingIsFullAndClosedAfterShutdown();
	ReceiveGivesTheBytesThenTheStoredError();
	ReceiveGivesConnectionClosedAfterThePeersFin();
	FailClosesAtOnceAndKeepsTheFirstError();
	DuplicateNeedsOutstandingData();
	DuplicateNeedsAnAckWithoutData();
	DuplicateNeedsTheWindowOfTheLastAck();
	DuplicateNeedsNoFin();
	GapDuplicatesStopAt255AndEndWhenTheGapFills();
	FinAfterTextCutByTheWindowIsNotTaken();
	MssIsReadFromTheSynOnly();
	OwnLimitCapsTheDefaultSegmentSize();
	FinHeldByTheWindowAlone();
	PeerSegmentSizeIsCappedByOurLimit();
	ZeroWindowProcessesAcknowledgmentAtRcvNxt();
	BothFullRingsGoOnWhenOneSideReads();
	ReceiverWindowWaitsForAHalfBuffer();
	NoWindowUpdateAfterPeerFin();
	SequenceDistancePast2GiB();
	FinAtRightEdgeIsOutsideWindow();
	NagleHoldsSmallTextUntilAcknowledged();
	NoDelaySendsSmallTextAtOnce();
	SenderSillyWindowRules();
	ReceiverWindowMovesInWholeSteps();
	DelayedAcknowledgmentAtTwoFullSegments();
	OverlapCutAtBothEdges();
	GapGetsThreeDuplicatesThenFillIsAcknowledged();
	ThreeDuplicateAcknowledgmentsRetransmitTheHead();
	TimeOutSendsFromSndUnaAgain();
	WindowShrinkBelowSentSendsNothingNew();
	BothRingsFullGoOnWhenOneSideReads();
	FinRidesOnTheLastTextAndAloneWithZeroWindow();
	SmallSendRingDoesNotWaitForDelayedAck(false);
	SmallSendRingDoesNotWaitForDelayedAck(true);
	return VhalCheck::Finish("TestTcpConnectionTransfer");
}
