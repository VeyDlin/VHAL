#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <numeric>
#include <string>
#include <string_view>
#include <vector>


// The out-of-order text of a connection with TcpOutOfOrder (RFC 9293 section 3.10.7.4 leaves it to the implementation). A segment beyond RCV.NXT
// is written ahead in the receive ring; when the gap fills, the bytes are published and RCV.NXT moves over them. Each test states the rule that
// it covers. The expected values are the bytes of the stream, and the state, the acknowledgment and the window of the ordered delivery of the same
// bytes, which the tests take from a run in which the segments come in order.
//
// The stream of the peer is the 24 letters below, from the sequence number firstByte on. Our ISS is 1000, so our SYN takes 1000 and our data
// starts at 1001; the peer's ISS is 5000 and its data starts at 5001 (the tests of TcpConnectionTest use the same numbers).
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsAck = TcpSegment::flagAcknowledge;
constexpr uint8 flagsAckPush = static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagPush);
constexpr uint8 flagsAckFin = static_cast<uint8>(TcpSegment::flagAcknowledge | TcpSegment::flagFin);
constexpr uint8 flagsSynAck = static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge);

constexpr uint32 ourIss = 1000U;
constexpr uint32 peerIss = 5000U;
constexpr uint32 firstByte = peerIss + 1U;
constexpr uint32 ourDataStart = ourIss + 1U;

constexpr std::string_view stream = "ABCDEFGHIJKLMNOPQRSTUVWX";

// One piece of the stream that the peer sends: the offsets of its first and of its end byte.
struct Piece {
	std::size_t start;
	std::size_t end;
};


// The outcome of a run: the bytes that the application reads at once, and the state, the acknowledgment and the window of the last ACK that the
// connection sends a second later, which is after the delayed ACK. acksWithoutData counts the pure ACKs of that moment: a duplicate ACK that is
// still owed would show here as an extra one.
struct Outcome {
	std::string bytes;
	TcpState state = TcpState::closed;
	uint32 acknowledgment = 0U;
	uint32 window = 0U;
	std::size_t acksWithoutData = 0U;
};


// The text of a piece of the stream.
std::string_view TextOf(Piece piece) {
	return stream.substr(piece.start, piece.end - piece.start);
}


// Opens the connection with ourIss, and completes the handshake with the peer's SYN,ACK, so that the connection is established and expects the
// peer's data at firstByte. The SYN and the ACK of ours are taken, so that the next Take gives only what the test's segments cause.
template <std::size_t OutOfOrderRanges>
void Establish(TcpConnectionTest::BasicHarness<OutOfOrderRanges>& harness, TcpConnectionTest::Peer& peer) {
	harness.Open(ourIss);
	harness.Take();
	TcpSegment reset;
	TcpSegment synAck = peer.Segment(flagsSynAck, peerIss, ourDataStart, std::string_view(), 8192U, 1460U);
	VHAL_CHECK(!harness.Deliver(synAck, reset));
	harness.Take();
}


// A segment of the peer that carries the pieces' text from firstByte plus its start.
TcpSegment PieceSegment(TcpConnectionTest::Peer& peer, Piece piece) {
	return peer.Segment(flagsAckPush, firstByte + static_cast<uint32>(piece.start), ourDataStart, TextOf(piece));
}


// Delivers the pieces in the given order, reads what is in the ring, and then takes what the connection sends at a second later.
template <std::size_t OutOfOrderRanges>
Outcome RunOrder(const std::vector<Piece>& pieces, const std::vector<std::size_t>& order) {
	TcpConnectionTest::BasicHarness<OutOfOrderRanges> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	for (std::size_t index : order) {
		TcpSegment reset;
		TcpSegment segment = PieceSegment(peer, pieces[index]);
		VHAL_CHECK(!harness.Deliver(segment, reset));
	}

	Outcome outcome;
	outcome.bytes = harness.Read(1024U);
	harness.now += 1000U;
	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	for (const TcpConnectionTest::Taken& item : taken) {
		if (item.data.empty()) {
			outcome.acknowledgment = item.header.acknowledgment;
			outcome.window = item.header.window;
			outcome.acksWithoutData++;
		}
	}

	outcome.state = harness.connection.State();
	return outcome;
}


// The order of every piece is delivered once: all permutations, from std::next_permutation, of the indexes of the pieces. The outcome of each
// order must equal the outcome of the ordered delivery, and the ordered delivery must be the stream itself.
template <std::size_t OutOfOrderRanges>
void CheckEveryOrder(const std::vector<Piece>& pieces, std::size_t expectedOrders) {
	std::vector<std::size_t> inOrder(pieces.size());
	std::iota(inOrder.begin(), inOrder.end(), std::size_t{ 0U });
	Outcome expected = RunOrder<OutOfOrderRanges>(pieces, inOrder);
	VHAL_CHECK(expected.bytes == std::string(stream));
	VHAL_CHECK(expected.state == TcpState::established);
	VHAL_CHECK_EQ(expected.acknowledgment, firstByte + static_cast<uint32>(stream.size()));
	VHAL_CHECK_EQ(expected.acksWithoutData, std::size_t{ 1U });

	std::vector<std::size_t> order = inOrder;
	std::size_t orders = 0U;
	do {
		Outcome outcome = RunOrder<OutOfOrderRanges>(pieces, order);
		VHAL_CHECK(outcome.bytes == expected.bytes);
		VHAL_CHECK(outcome.state == expected.state);
		VHAL_CHECK_EQ(outcome.acknowledgment, expected.acknowledgment);
		VHAL_CHECK_EQ(outcome.window, expected.window);
		VHAL_CHECK_EQ(outcome.acksWithoutData, expected.acksWithoutData);
		orders++;
	} while (std::next_permutation(order.begin(), order.end()));

	VHAL_CHECK_EQ(orders, expectedOrders);
}


// Three segments that touch: the middle one joins the two others, which are then two ranges with a gap between them.
void OrdersOfThreeDisjointSegments() {
	std::vector<Piece> pieces{ { 0U, 8U }, { 8U, 16U }, { 16U, 24U } };
	CheckEveryOrder<4U>(pieces, 6U);
}


// Four segments that overlap each other on both edges.
void OrdersOfFourOverlappingSegments() {
	std::vector<Piece> pieces{ { 0U, 7U }, { 5U, 12U }, { 10U, 17U }, { 15U, 24U } };
	CheckEveryOrder<4U>(pieces, 24U);
}


// A segment that begins before RCV.NXT, crosses it and ends inside a range, and a segment that covers two ranges and the in-order text.
void OrdersOfCrossingAndCoveringSegments() {
	std::vector<Piece> crossing{ { 0U, 4U }, { 2U, 12U }, { 10U, 24U } };
	CheckEveryOrder<4U>(crossing, 6U);
	std::vector<Piece> covering{ { 0U, 2U }, { 4U, 6U }, { 8U, 10U }, { 0U, 24U } };
	CheckEveryOrder<4U>(covering, 24U);
}


// Four segments of which one covers the others: the covering one may come before, between or after them, and it joins several ranges.
void OrdersOfSegmentsWithAFullCover() {
	std::vector<Piece> pieces{ { 3U, 6U }, { 9U, 12U }, { 14U, 18U }, { 0U, 24U } };
	CheckEveryOrder<4U>(pieces, 24U);
}


// With a list of one range, a segment that touches no range is dropped and owes its duplicate ACK; the peer sends it again after the gap fills.
// The dropped bytes are not in the ring, and the window does not change.
void ListFullDropsSegmentThatTouchesNoRange() {
	TcpConnectionTest::BasicHarness<1U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 10U, ourDataStart, "KLM"), reset));
	harness.now += 1U;
	std::vector<TcpConnectionTest::Taken> afterFirst = harness.Take();
	VHAL_CHECK_EQ(afterFirst.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(afterFirst[0].header.acknowledgment, firstByte);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 20U, ourDataStart, "UVW"), reset));
	std::vector<TcpConnectionTest::Taken> afterDropped = harness.Take();
	VHAL_CHECK_EQ(afterDropped.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(afterDropped[0].header.acknowledgment, firstByte);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCDEFGHIJ"), reset));
	std::vector<TcpConnectionTest::Taken> afterFill = harness.Take();
	VHAL_CHECK_EQ(afterFill.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(afterFill[0].header.acknowledgment, firstByte + 13U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 13U, ourDataStart, "NOPQRSTU"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 20U, ourDataStart, "UVW"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCDEFGHIJKLMNOPQRSTUVW");
}


// The edge of the window is the place up to which the ring has room: a segment that crosses the edge is written up to it, and the bytes beyond
// the edge are not written. The ring of 16 bytes offers a window of 16 from RCV.NXT, so the room for the text ahead of RCV.NXT is the whole ring.
void SegmentCrossingTheWindowEdgeIsCut() {
	TcpConnectionTest::BasicHarness<4U> harness(16U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 8U, ourDataStart, "IJKLMNOPQRST"), reset));
	// The ACK of the text beyond RCV.NXT offers the window up to the edge: the bytes written ahead do not shrink it, since they lie inside it.
	std::vector<TcpConnectionTest::Taken> window = harness.Take();
	VHAL_CHECK_EQ(window.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(window[0].header.window, uint16{ 16U });

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCDEFGH"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCDEFGHIJKLMNOP");
}


// A segment that starts beyond the window is not written, and it is answered with an ACK.
void SegmentBeyondTheWindowIsNotWritten() {
	TcpConnectionTest::BasicHarness<4U> harness(16U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 16U, ourDataStart, "QRSTUVWX"), reset));
	std::vector<TcpConnectionTest::Taken> answer = harness.Take();
	VHAL_CHECK_EQ(answer.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(answer[0].header.acknowledgment, firstByte);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCDEFGHIJKLMNOP"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCDEFGHIJKLMNOP");
}


// The application reads between two segments: the ranges keep their places from RCV.NXT, which the reads do not move. A range written at offset
// six behind four held bytes is published at the place it was written to, after the four bytes are read.
void ReadBetweenSegmentsKeepsTheOffsets() {
	TcpConnectionTest::BasicHarness<4U> harness(32U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 10U, ourDataStart, "KLMN"), reset));
	VHAL_CHECK(harness.Read(4U) == "ABCD");
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGHIJ"), reset));
	VHAL_CHECK(harness.Read(64U) == "EFGHIJKLMN");
}


// A FIN beyond RCV.NXT is remembered once. A second FIN with another number is a wrong peer: it is not taken, and the text beyond the first FIN is
// not written. The FIN is taken when RCV.NXT reaches its number, and then the state moves to CLOSE-WAIT.
void FinBeyondRcvNxtIsRememberedOnce() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 4U, ourDataStart), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 8U, ourDataStart), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	std::vector<TcpConnectionTest::Taken> beyond = harness.Take();
	VHAL_CHECK_EQ(beyond.size(), std::size_t{ 3U });
	VHAL_CHECK_EQ(beyond[0].header.acknowledgment, firstByte);
	VHAL_CHECK(harness.connection.State() == TcpState::established);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCD");
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	std::vector<TcpConnectionTest::Taken> afterFin = harness.Take();
	VHAL_CHECK_EQ(afterFin.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(afterFin[0].header.acknowledgment, firstByte + 5U);
}


// A FIN that arrives after a range was written ahead cuts the range at its number: the bytes beyond the FIN are not written, and the FIN is taken
// when the gap fills up to it.
void FinCutsTheRangesWrittenAhead() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 6U, ourDataStart), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCDEF");
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
}


// A connection that ends, and one that is opened again on the same memory, forget the ranges and the FIN of the old one: the new connection's
// in-order bytes are not joined with a range of the old one, and its stream does not end at the old FIN.
void ReopenForgetsTheRanges() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 12U, ourDataStart), reset));
	harness.connection.Fail(ResultStatus::connectionReset);

	Establish(harness, peer);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCD");
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// After the first gap fills, a second gap still lies ahead of RCV.NXT. A segment at RCV.NXT that fills a part of that second gap is a segment that
// fills part of a gap, so its ACK goes out at once (RFC 5681 section 4.2). Once no range is left, a segment at RCV.NXT is in order again and its
// ACK waits for the delayed ACK time.
void SegmentFillingPartOfASecondGapAcksAtOnce() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 16U, ourDataStart, "QRST"), reset));
	harness.Take();

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	std::vector<TcpConnectionTest::Taken> firstGap = harness.Take();
	VHAL_CHECK(firstGap.size() == 1U && firstGap[0].header.acknowledgment == firstByte + 8U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 8U, ourDataStart, "IJ"), reset));
	std::vector<TcpConnectionTest::Taken> partOfSecond = harness.Take();
	VHAL_CHECK(partOfSecond.size() == 1U && partOfSecond[0].header.acknowledgment == firstByte + 10U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 10U, ourDataStart, "KLMNOP"), reset));
	std::vector<TcpConnectionTest::Taken> secondFilled = harness.Take();
	VHAL_CHECK(secondFilled.size() == 1U && secondFilled[0].header.acknowledgment == firstByte + 20U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 20U, ourDataStart, "UVWX"), reset));
	VHAL_CHECK_EQ(harness.Take().size(), std::size_t{ 0U });
	harness.now += 200U;
	std::vector<TcpConnectionTest::Taken> delayed = harness.Take();
	VHAL_CHECK(delayed.size() == 1U && delayed[0].header.acknowledgment == firstByte + 24U);
	VHAL_CHECK(harness.Read(64U) == "ABCDEFGHIJKLMNOPQRSTUVWX");
}


// A FIN beyond RCV.NXT is a gap in the sequence space, since the bytes before it are missing. A segment that fills part of that gap gets its ACK
// at once, as in the other gaps (RFC 5681 section 4.2).
void SegmentFillingAGapBeforeARememberedFinGetsItsAckAtOnce() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 8U, ourDataStart), reset));
	harness.Take();

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	std::vector<TcpConnectionTest::Taken> filled = harness.Take();
	VHAL_CHECK(filled.size() == 1U && filled[0].header.acknowledgment == firstByte + 4U);

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EF"), reset));
	std::vector<TcpConnectionTest::Taken> partOfFinGap = harness.Take();
	VHAL_CHECK(partOfFinGap.size() == 1U && partOfFinGap[0].header.acknowledgment == firstByte + 6U);
	VHAL_CHECK(harness.connection.State() == TcpState::established);
}


// A FIN that arrives first, with its text after it, takes the connection to CLOSE-WAIT when the gap fills.
void FinFirstThenTheGapFills() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 3U, ourDataStart), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABC"), reset));
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK(harness.Read(64U) == "ABC");
}


// A released connection that gets text beyond RCV.NXT sends a RST, as it does for text in order.
void ReleasedConnectionResetsForTextBeyondRcvNxt() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	harness.connection.Release(harness.now);
	TcpSegment reset;

	VHAL_CHECK(harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	VHAL_CHECK(reset.Has(TcpSegment::flagReset));
	VHAL_CHECK_EQ(reset.sequence, ourDataStart);
}


// The bytes of the gap are not the peer's last word: the later bytes at a place that was written ahead are written, and the earlier ones that
// were published are not touched.
void LaterBytesAtAWrittenAheadPlaceAreWritten() {
	TcpConnectionTest::BasicHarness<4U> harness;
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;

	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "EFGH"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, "XXXX"), reset));
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, "ABCD"), reset));
	VHAL_CHECK(harness.Read(64U) == "ABCDXXXX");
}


// The sequence numbers and the ring both wrap: the peer's ISS is 2^32 - 16, so the data crosses zero, and the ring of 32 bytes is used three times
// over. Each round sends 24 bytes, the last 8 first, so that a gap is written ahead and then fills, and the application reads the 24 bytes, which
// opens the window for the next round.
void SequenceAndRingWrapWithGaps() {
	constexpr uint32 wrapIss = 0xFFFFFFF0U;
	TcpConnectionTest::BasicHarness<4U> harness(32U);
	TcpConnectionTest::Peer peer;
	harness.Open(ourIss);
	harness.Take();
	TcpSegment reset;
	TcpSegment synAck = peer.Segment(flagsSynAck, wrapIss, ourDataStart, std::string_view(), 8192U, 1460U);
	VHAL_CHECK(!harness.Deliver(synAck, reset));
	harness.Take();

	std::string_view head = "ABCDEFGHIJKLMNOP";
	std::string_view tail = "QRSTUVWX";
	for (uint32 round = 0U; round < 3U; round++) {
		uint32 base = wrapIss + 1U + round * 24U;
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, base + 16U, ourDataStart, tail), reset));
		VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, base, ourDataStart, head), reset));
		VHAL_CHECK(harness.Read(64U) == std::string(head) + std::string(tail));
	}

	harness.now += 1000U;
	std::vector<TcpConnectionTest::Taken> taken = harness.Take();
	VHAL_CHECK_EQ(taken.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(taken[0].header.acknowledgment, wrapIss + 1U + 3U * 24U);
}


// The gap fills, and then the state is the state of the same bytes in order. Two full segments make the second one owe the ACK at once, so the
// ACK of the gap that fills is the same as the ACK of the ordered segments, and both have the same window and no duplicate.
void GapFillGivesTheAckOfTheOrderedDelivery() {
	std::string fullOne(1460U, 'a');
	std::string fullTwo(1460U, 'b');

	TcpConnectionTest::BasicHarness<4U> ordered(4096U);
	TcpConnectionTest::Peer orderedPeer;
	Establish(ordered, orderedPeer);
	TcpSegment reset;
	VHAL_CHECK(!ordered.Deliver(orderedPeer.Segment(flagsAckPush, firstByte, ourDataStart, fullOne), reset));
	VHAL_CHECK(!ordered.Deliver(orderedPeer.Segment(flagsAckPush, firstByte + 1460U, ourDataStart, fullTwo), reset));
	std::vector<TcpConnectionTest::Taken> orderedAcks = ordered.Take();
	VHAL_CHECK_EQ(orderedAcks.size(), std::size_t{ 1U });

	TcpConnectionTest::BasicHarness<4U> gap(4096U);
	TcpConnectionTest::Peer gapPeer;
	Establish(gap, gapPeer);
	VHAL_CHECK(!gap.Deliver(gapPeer.Segment(flagsAckPush, firstByte + 1460U, ourDataStart, fullTwo), reset));
	std::vector<TcpConnectionTest::Taken> duplicates = gap.Take();
	VHAL_CHECK_EQ(duplicates.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(duplicates[0].header.acknowledgment, firstByte);
	VHAL_CHECK(!gap.Deliver(gapPeer.Segment(flagsAckPush, firstByte, ourDataStart, fullOne), reset));
	std::vector<TcpConnectionTest::Taken> filled = gap.Take();
	VHAL_CHECK_EQ(filled.size(), std::size_t{ 1U });
	VHAL_CHECK_EQ(filled[0].header.acknowledgment, orderedAcks[0].header.acknowledgment);
	VHAL_CHECK_EQ(filled[0].header.window, orderedAcks[0].header.window);
	VHAL_CHECK(gap.Read(4096U) == fullOne + fullTwo);
}


// The remembered FIN belongs to the life that remembered it. An abort ends the life and forgets its ranges and its FIN (ForgetWrittenAhead). The
// next connection in the same slot has its own FIN, at a later place than the old one: the gap fills up to the old place without ending the
// stream, and the new FIN ends it when the bytes reach it.
void ForgottenFinDoesNotStayForTheNextLife() {
	TcpConnectionTest::BasicHarness<4U> harness(4096U);
	TcpConnectionTest::Peer peer;
	Establish(harness, peer);
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 4U, ourDataStart, std::string_view()), reset));
	harness.Take();
	VHAL_CHECK(harness.connection.Abort(reset));

	Establish(harness, peer);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckFin, firstByte + 6U, ourDataStart, std::string_view()), reset));
	harness.Take();
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte, ourDataStart, stream.substr(0U, 4U)), reset));
	harness.Take();
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(!harness.Deliver(peer.Segment(flagsAckPush, firstByte + 4U, ourDataStart, stream.substr(4U, 2U)), reset));
	harness.Take();
	VHAL_CHECK(harness.connection.State() == TcpState::closeWait);
	VHAL_CHECK(harness.Read(64U) == "ABCDEF");
}


}


int main() {
	OrdersOfThreeDisjointSegments();
	OrdersOfFourOverlappingSegments();
	OrdersOfCrossingAndCoveringSegments();
	OrdersOfSegmentsWithAFullCover();
	ListFullDropsSegmentThatTouchesNoRange();
	SegmentCrossingTheWindowEdgeIsCut();
	SegmentBeyondTheWindowIsNotWritten();
	ReadBetweenSegmentsKeepsTheOffsets();
	FinBeyondRcvNxtIsRememberedOnce();
	FinCutsTheRangesWrittenAhead();
	ReopenForgetsTheRanges();
	FinFirstThenTheGapFills();
	ReleasedConnectionResetsForTextBeyondRcvNxt();
	LaterBytesAtAWrittenAheadPlaceAreWritten();
	SequenceAndRingWrapWithGaps();
	GapFillGivesTheAckOfTheOrderedDelivery();
	SegmentFillingPartOfASecondGapAcksAtOnce();
	SegmentFillingAGapBeforeARememberedFinGetsItsAckAtOnce();
	ForgottenFinDoesNotStayForTheNextLife();
	return VhalCheck::Finish("TestTcpConnectionOutOfOrder");
}
