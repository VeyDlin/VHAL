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
#include <vector>


// The transfer of a connection: the sequence numbers, the windows, the segments that are sent, and the acknowledgments that are owed. Each
// test states the rule of RFC 9293 that it covers, and its expected values are worked out by hand in the comments.
using TcpIp::TcpConnection;
using TcpIp::TcpSegment;
using TcpIp::TcpState;


namespace {


constexpr uint8 flagsAck = TcpSegment::flagAcknowledge;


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


// RFC 9293 section 3.3.1 and 3.4: the sequence numbers are modulo 2^32, and a comparison holds while the distance is below 2^31. Both sides
// send and receive 2147516415 bytes, so the distance from the initial numbers is more than 2^31, and our sequence numbers pass 2^32 on the
// way. The distance of our SND.NXT from ISS is 0x80007FFF bytes, so SND.NXT ends at 0xFFFFF001 + 0x80007FFF mod 2^32 = 0x80007000, and the
// peer's next byte ends at 0x40000001 + 0x80007FFF = 0xC0008000. The check of each chunk is a memcmp with the pattern, so a byte that is
// taken from a shifted place is seen at once.
void SequenceDistancePast2GiB() {
	TcpConnectionTest::Harness harness(chunkBytes);
	TcpConnectionTest::Peer peer;
	harness.Open(ourInitial);
	harness.Take();

	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), peerInitial, ourInitial + 1U, "", 65535U, 65535U), reset));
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
	harness.Open(1000U);
	harness.Take();
	TcpSegment reset;
	VHAL_CHECK(!harness.Deliver(peer.Segment(static_cast<uint8>(TcpSegment::flagSyn | TcpSegment::flagAcknowledge), 5000U, 1001U, "", 8192U), reset));
	harness.Take();

	std::vector<uint8> text(2048U, static_cast<uint8>('x'));
	TcpSegment withFin = Segment(static_cast<uint8>(TcpSegment::flagFin | TcpSegment::flagAcknowledge), 5001U, 1001U, text, 8192U);
	VHAL_CHECK(!harness.Deliver(withFin, reset));
	VHAL_CHECK(harness.connection.State() == TcpState::established);
	VHAL_CHECK(!harness.connection.Status().peerClosed);

	std::vector<TcpConnectionTest::Taken> acks = harness.Take();
	VHAL_CHECK_EQ(acks.size(), 1U);
	if (acks.size() == 1U) {
		VHAL_CHECK_EQ(acks[0].header.acknowledgment, 7049U);
	}

	VHAL_CHECK(harness.Read(4096U).size() == 2048U);
}


}


int main() {
	SequenceDistancePast2GiB();
	FinAtRightEdgeIsOutsideWindow();
	return VhalCheck::Finish("TestTcpConnectionTransfer");
}
