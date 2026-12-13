#include "Vectors.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>
#include <span>


// The Internet checksum of RFC 1071 and the incremental update of RFC 1624 section 3. The expected values are the hand-computed sums of
// the RFCs and of the vectors in Vectors.h, not values from the code under test.
using TcpIp::InternetChecksum;


// The example of RFC 1071 section 3: the words 0001, F203, F4F5, F6F7 sum to DDF2 in one's-complement arithmetic, and the checksum is
// the complement, 220D.
static void MatchesTheRfc1071Example() {
	std::array<uint8, 8> data = { 0x00, 0x01, 0xF2, 0x03, 0xF4, 0xF5, 0xF6, 0xF7 };
	InternetChecksum checksum;
	checksum.Add(data);
	VHAL_CHECK_EQ(checksum.Finish(), 0x220D);
}


// The same bytes fed in pieces that cut the words, one byte at a time, and in an odd piece of three bytes. A cut inside a word must carry
// the pending byte into the next piece, so every split gives 220D.
static void OddLengthPiecesGiveTheSameChecksum() {
	std::array<uint8, 8> data = { 0x00, 0x01, 0xF2, 0x03, 0xF4, 0xF5, 0xF6, 0xF7 };

	InternetChecksum oneByteAtATime;
	for (std::size_t index = 0; index < data.size(); index++) {
		oneByteAtATime.Add(std::span<const uint8>(data.data() + index, 1));
	}
	VHAL_CHECK_EQ(oneByteAtATime.Finish(), 0x220D);

	InternetChecksum oddPieces;
	oddPieces.Add(std::span<const uint8>(data.data(), 1));
	oddPieces.Add(std::span<const uint8>(data.data() + 1, 2));
	oddPieces.Add(std::span<const uint8>(data.data() + 3, 3));
	oddPieces.Add(std::span<const uint8>(data.data() + 6, 2));
	VHAL_CHECK_EQ(oddPieces.Finish(), 0x220D);

	InternetChecksum threeThenFive;
	threeThenFive.Add(std::span<const uint8>(data.data(), 3));
	threeThenFive.Add(std::span<const uint8>(data.data() + 3, 5));
	VHAL_CHECK_EQ(threeThenFive.Finish(), 0x220D);
}


// A single byte 01 is the word 0100 with a zero byte padded on its right: the sum is 0100 and the checksum is FEFF. An empty piece in
// between does not change the sum or the pending byte.
static void SingleOddByteIsPaddedWithAZero() {
	std::array<uint8, 1> data = { 0x01 };
	InternetChecksum checksum;
	checksum.Add(data);
	VHAL_CHECK_EQ(checksum.Finish(), 0xFEFF);

	InternetChecksum withEmptyPiece;
	withEmptyPiece.Add(data);
	withEmptyPiece.Add(std::span<const uint8>());
	VHAL_CHECK_EQ(withEmptyPiece.Finish(), 0xFEFF);
}


// Zero bytes sum to zero, and the complement of zero is 0xFFFF. An empty message has the same checksum.
static void ZeroBytesGiveAllOnes() {
	std::array<uint8, 4> zeros = { 0x00, 0x00, 0x00, 0x00 };
	InternetChecksum checksum;
	checksum.Add(zeros);
	VHAL_CHECK_EQ(checksum.Finish(), 0xFFFF);

	InternetChecksum empty;
	VHAL_CHECK_EQ(empty.Finish(), 0xFFFF);
}


// The first 20 bytes of the echo datagram carry their own checksum 9B37. Summed with it in place, the header gives 0, which is how a
// received header verifies.
static void HeaderWithItsChecksumVerifiesAsZero() {
	InternetChecksum checksum;
	checksum.Add(std::span<const uint8>(TcpIpVectors::ipv4EchoDatagram.data(), 20));
	VHAL_CHECK_EQ(checksum.Finish(), 0);
}


// The TTL of the echo datagram changes from 64 to 63. The word 4001 (TTL and protocol) becomes 3F01, and the header checksum changes from
// 9B37 to 9C37. The update of RFC 1624 eqn. 3 from 9B37 gives 9C37, the same value as a full recompute of the changed header, which is
// checked here too.
static void IncrementalUpdateMatchesTheRecomputeAfterATtlChange() {
	VHAL_CHECK_EQ(InternetChecksum::Update(0x9B37, 0x4001, 0x3F01), 0x9C37);

	std::array<uint8, 20> changed = {
		0x45, 0x00, 0x00, 0x24, 0x1C, 0x46, 0x40, 0x00, 0x3F, 0x01, 0x00, 0x00, 0xC0, 0xA8, 0x01, 0x0A, 0xC0, 0xA8, 0x01, 0x01
	};
	InternetChecksum recomputed;
	recomputed.Add(changed);
	VHAL_CHECK_EQ(recomputed.Finish(), 0x9C37);

	changed[10] = 0x9C;
	changed[11] = 0x37;
	InternetChecksum verified;
	verified.Add(changed);
	VHAL_CHECK_EQ(verified.Finish(), 0);
}


// An update that changes nothing returns the checksum it was given.
static void UpdateWithUnchangedWordKeepsTheChecksum() {
	VHAL_CHECK_EQ(InternetChecksum::Update(0x9B37, 0x4001, 0x4001), 0x9B37);
}


int main() {
	MatchesTheRfc1071Example();
	OddLengthPiecesGiveTheSameChecksum();
	SingleOddByteIsPaddedWithAZero();
	ZeroBytesGiveAllOnes();
	HeaderWithItsChecksumVerifiesAsZero();
	IncrementalUpdateMatchesTheRecomputeAfterATtlChange();
	UpdateWithUnchangedWordKeepsTheChecksum();
	return VhalCheck::Finish("TestInternetChecksum");
}
