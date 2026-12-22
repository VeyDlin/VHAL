#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>


// The TCP segment of RFC 9293 section 3.1. The two vectors are written out by hand, and their checksums are worked out in their comments.
// The checksum covers the pseudo-header of RFC 9293 section 3.1 with the source 10.0.0.1, the destination 10.0.0.2 and protocol 6.
using TcpIp::TcpSegment;


static const Ipv4Address sourceAddress(10, 0, 0, 1);
static const Ipv4Address destinationAddress(10, 0, 0, 2);


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// A SYN from port 5000 to port 80 with the MSS option 1460, 24 bytes. Sequence 0x01020304, window 8192, data offset 6. The 16-bit words
// with the checksum at zero are 1388, 0050, 0102, 0304, 0000, 0000, 6002, 2000, 0000, 0000, 0204, 05B4, with decimal values 5000, 80, 258,
// 772, 0, 0, 24578, 8192, 0, 0, 516, 1460. They total 40856. The pseudo-header words are 0A00, 0001, 0A00, 0002, 0006 and the length 0018,
// with decimal values 2560, 1, 2560, 2, 6, 24, which total 5153. The sum is 46009, below 65536, and its complement is 65535 - 46009 = 19526,
// which is 0x4C46.
static constexpr std::array<uint8, 24> synVector = {
	0x13, 0x88, 0x00, 0x50, 0x01, 0x02, 0x03, 0x04, 0x00, 0x00, 0x00, 0x00, 0x60, 0x02, 0x20, 0x00,
	0x4C, 0x46, 0x00, 0x00, 0x02, 0x04, 0x05, 0xB4
};


// A data segment from port 80 to port 5000: sequence 1, acknowledgment 256, flags ACK and PSH, window 4096, and the data "abc", so 23 bytes
// with an odd data length. The words with the checksum at zero are 0050, 1388, 0000, 0001, 0000, 0100, 5018, 1000, 0000, 0000, 6162 and
// 6300, the last one the data byte c with a zero byte padded on its right. They total 80211, with decimal values 80, 5000, 0, 1, 0, 256, 20504,
// 4096, 0, 0, 24930 and 25344. The pseudo-header has the length 0017, and it totals 5152 with the other pseudo-header words. The sum is
// 85363 = 65536 + 19827, and folding in the carry gives 19828. The complement is 65535 - 19828 = 45707, which is 0xB28B.
static constexpr std::array<uint8, 23> dataVector = {
	0x00, 0x50, 0x13, 0x88, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x01, 0x00, 0x50, 0x18, 0x10, 0x00,
	0xB2, 0x8B, 0x00, 0x00, 0x61, 0x62, 0x63
};


// The sum of the 16-bit words of the bytes, the last byte padded with zero, folded to 16 bits. It is written apart from the codec, so a test
// that uses it to seal a segment does not depend on the code it checks.
static uint32 SumWords(std::span<const uint8> bytes) {
	uint32 total = 0;
	for (std::size_t index = 0; index < bytes.size(); index += 2) {
		uint32 high = bytes[index];
		uint32 low = index + 1 < bytes.size() ? bytes[index + 1] : 0U;
		total += (high << 8U) | low;
	}

	while (total > 0xFFFFU) {
		total = (total & 0xFFFFU) + (total >> 16U);
	}

	return total;
}


// Writes the checksum of a segment of the 10.0.0.1 to 10.0.0.2 connection: the pseudo-header, then the segment with its checksum at zero.
static void SealChecksum(std::span<uint8> segment) {
	segment[16] = 0;
	segment[17] = 0;
	uint32 length = static_cast<uint32>(segment.size());
	std::array<uint8, 12> pseudoHeader = {
		10, 0, 0, 1, 10, 0, 0, 2, 0, 6, static_cast<uint8>(length >> 8U), static_cast<uint8>(length & 0xFFU)
	};

	uint32 total = SumWords(pseudoHeader) + SumWords(segment);
	while (total > 0xFFFFU) {
		total = (total & 0xFFFFU) + (total >> 16U);
	}

	uint32 checksum = 0xFFFFU - total;
	segment[16] = static_cast<uint8>(checksum >> 8U);
	segment[17] = static_cast<uint8>(checksum & 0xFFU);
}


// A SYN of the connection with the given header length, its options after the 20 fixed bytes, and the checksum sealed. The options must fill
// the header exactly.
static std::vector<uint8> SynWithOptions(const std::vector<uint8>& options) {
	std::vector<uint8> segment = {
		0x13, 0x88, 0x00, 0x50, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x20, 0x00,
		0x00, 0x00, 0x00, 0x00
	};

	uint8 dataOffset = static_cast<uint8>((20U + options.size()) / 4U);
	segment[12] = static_cast<uint8>(dataOffset << 4U);
	segment.insert(segment.end(), options.begin(), options.end());
	SealChecksum(segment);
	return segment;
}


// The SYN decodes to its ports, sequence, acknowledgment, flags, window and its MSS, and it has no data.
static void DecodesTheSynWithItsMssOption() {
	std::span<const uint8> segment(synVector.data(), synVector.size());
	Result<TcpSegment> decoded = TcpSegment::Decode(sourceAddress, destinationAddress, segment);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const TcpSegment& value = decoded.Value();
		VHAL_CHECK_EQ(value.sourcePort, 5000);
		VHAL_CHECK_EQ(value.destinationPort, 80);
		VHAL_CHECK_EQ(value.sequence, 0x01020304U);
		VHAL_CHECK_EQ(value.acknowledgment, 0U);
		VHAL_CHECK_EQ(value.flags, TcpSegment::flagSyn);
		VHAL_CHECK_EQ(value.window, 0x2000);
		VHAL_CHECK_EQ(value.maximumSegmentSize, 1460);
		VHAL_CHECK_EQ(value.HeaderSize(), 24U);
		VHAL_CHECK_EQ(value.data.size(), 0U);
		VHAL_CHECK_EQ(value.SequenceLength(), 1U);
	}
}


// The SYN encodes byte-exact against its vector, with the checksum 4C46 that the encoder computes, and it returns the 24 bytes written.
static void EncodesTheSynByteExact() {
	TcpSegment syn;
	syn.sourcePort = 5000;
	syn.destinationPort = 80;
	syn.sequence = 0x01020304U;
	syn.acknowledgment = 0U;
	syn.flags = TcpSegment::flagSyn;
	syn.window = 0x2000;
	syn.maximumSegmentSize = 1460;

	std::array<uint8, 24> buffer{};
	Result<std::size_t> written = syn.Encode(sourceAddress, destinationAddress, buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 24U);
	VHAL_CHECK(buffer == synVector);
}


// The data segment decodes with its data of an odd length, "abc", a view that starts at byte 20. Its flags are ACK and PSH, and it has 3
// sequence numbers.
static void DecodesTheDataSegmentWithAnOddLength() {
	std::span<const uint8> segment(dataVector.data(), dataVector.size());
	Result<TcpSegment> decoded = TcpSegment::Decode(sourceAddress, destinationAddress, segment);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const TcpSegment& value = decoded.Value();
		VHAL_CHECK_EQ(value.sourcePort, 80);
		VHAL_CHECK_EQ(value.destinationPort, 5000);
		VHAL_CHECK_EQ(value.sequence, 1U);
		VHAL_CHECK_EQ(value.acknowledgment, 256U);
		VHAL_CHECK_EQ(value.flags, TcpSegment::flagAcknowledge | TcpSegment::flagPush);
		VHAL_CHECK_EQ(value.window, 4096);
		VHAL_CHECK_EQ(value.maximumSegmentSize, 0);
		VHAL_CHECK_EQ(value.HeaderSize(), 20U);
		VHAL_CHECK_EQ(value.data.size(), 3U);
		VHAL_CHECK(value.data[0] == 0x61 && value.data[1] == 0x62 && value.data[2] == 0x63);
		VHAL_CHECK(value.data.data() == segment.data() + 20);
		VHAL_CHECK_EQ(value.SequenceLength(), 3U);
	}
}


// The data segment encodes byte-exact, 23 bytes, with the checksum B28B. The data is copied to byte 20, and the checksum covers it.
static void EncodesTheDataSegmentByteExact() {
	std::array<uint8, 3> text = { 0x61, 0x62, 0x63 };

	TcpSegment segment;
	segment.sourcePort = 80;
	segment.destinationPort = 5000;
	segment.sequence = 1U;
	segment.acknowledgment = 256U;
	segment.flags = TcpSegment::flagAcknowledge | TcpSegment::flagPush;
	segment.window = 4096;
	segment.data = text;

	std::array<uint8, 23> buffer{};
	Result<std::size_t> written = segment.Encode(sourceAddress, destinationAddress, buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 23U);
	VHAL_CHECK(buffer == dataVector);
}


// EncodeHeader writes the header in front of data that is already in place: the same bytes as Encode, with the data left as it is.
static void EncodeHeaderWritesTheHeaderInFrontOfTheData() {
	TcpSegment segment;
	segment.sourcePort = 80;
	segment.destinationPort = 5000;
	segment.sequence = 1U;
	segment.acknowledgment = 256U;
	segment.flags = TcpSegment::flagAcknowledge | TcpSegment::flagPush;
	segment.window = 4096;

	std::array<uint8, 23> buffer{};
	buffer[20] = 0x61;
	buffer[21] = 0x62;
	buffer[22] = 0x63;
	Result<std::size_t> written = segment.EncodeHeader(sourceAddress, destinationAddress, buffer, 3);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 23U);
	VHAL_CHECK(buffer == dataVector);
}


// A segment shorter than the 20-byte header is refused with invalidData, and so is a data offset below 5, one that points past the end, and
// one of 15 words in a 23-byte segment. These are the size and offset checks, which come before the checksum.
static void RefusesAShortSegmentAndBadDataOffsets() {
	std::array<uint8, 19> shortSegment{};
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, shortSegment)), ResultStatus::invalidData);

	std::array<uint8, 20> lowOffset = { 0x13, 0x88, 0x00, 0x50, 0, 0, 0, 0, 0, 0, 0, 0, 0x40, 0x02, 0x20, 0x00, 0, 0, 0, 0 };
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, lowOffset)), ResultStatus::invalidData);

	std::array<uint8, 22> shortHeader{};
	for (std::size_t index = 0; index < shortHeader.size(); index++) {
		shortHeader[index] = synVector[index];
	}

	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, shortHeader)), ResultStatus::invalidData);

	std::array<uint8, 23> longOffset = dataVector;
	longOffset[12] = 0xF0;
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, longOffset)), ResultStatus::invalidData);
}


// The checksum is checked with the pseudo-header: one changed data byte gives checksumMismatch. A checksum of zero is not an exception
// for TCP, as it is for UDP, so the SYN with its checksum set to zero is refused too.
static void RefusesAChecksumThatDoesNotVerify() {
	std::array<uint8, 23> changed = dataVector;
	changed[22] = 0x64;
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, changed)), ResultStatus::checksumMismatch);

	std::array<uint8, 24> zeroChecksum = synVector;
	zeroChecksum[16] = 0;
	zeroChecksum[17] = 0;
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, zeroChecksum)), ResultStatus::checksumMismatch);

	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, Ipv4Address(10, 0, 0, 9), synVector)), ResultStatus::checksumMismatch);
}


// The MSS option after two NOPs is read: the header is 28 bytes with the padding of the End of the list after it.
static void ReadsTheMssOptionAfterNops() {
	std::vector<uint8> segment = SynWithOptions({ 0x01, 0x01, 0x02, 0x04, 0x05, 0xB4, 0x00, 0x00 });
	Result<TcpSegment> decoded = TcpSegment::Decode(sourceAddress, destinationAddress, segment);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().maximumSegmentSize, 1460);
		VHAL_CHECK_EQ(decoded.Value().data.size(), 0U);
	}
}


// An option of an unknown kind is skipped by its length, and the MSS option behind it is read.
static void SkipsAnUnknownOptionByItsLength() {
	std::vector<uint8> segment = SynWithOptions({ 0x42, 0x03, 0xAA, 0x02, 0x04, 0x05, 0xB4, 0x00 });
	Result<TcpSegment> decoded = TcpSegment::Decode(sourceAddress, destinationAddress, segment);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().maximumSegmentSize, 1460);
	}
}


// The End of the option list stops the reading: the MSS option behind it is padding and is not read, so the MSS is 0.
static void DoesNotReadAnOptionBehindTheEnd() {
	std::vector<uint8> segment = SynWithOptions({ 0x00, 0x02, 0x04, 0x05, 0xB4, 0x00, 0x00, 0x00 });
	Result<TcpSegment> decoded = TcpSegment::Decode(sourceAddress, destinationAddress, segment);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().maximumSegmentSize, 0);
	}
}


// An option whose length is 0 or 1 is refused with invalidData, since a length counts the kind and the length byte and so is at least 2.
static void RefusesAnOptionLengthBelowTwo() {
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, SynWithOptions({ 0x42, 0x00, 0x00, 0x00 }))),
		ResultStatus::invalidData);
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, SynWithOptions({ 0x42, 0x01, 0x00, 0x00 }))),
		ResultStatus::invalidData);
}


// An option whose length runs past the header is refused with invalidData: a length of 5 at byte 20 of a 24-byte header ends at byte 25.
static void RefusesAnOptionPastTheHeader() {
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, SynWithOptions({ 0x42, 0x05, 0x00, 0x00 }))),
		ResultStatus::invalidData);
}


// The MSS option must have the length 4: a length of 3 is refused with invalidData.
static void RefusesAnMssOptionOfAnotherLength() {
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, SynWithOptions({ 0x02, 0x03, 0x05, 0x00 }))),
		ResultStatus::invalidData);
}


// An option kind at the last byte of the header has no length byte inside the header, so it is refused with invalidData.
static void RefusesAKindWithoutItsLength() {
	VHAL_CHECK_EQ(StatusOf(TcpSegment::Decode(sourceAddress, destinationAddress, SynWithOptions({ 0x01, 0x01, 0x01, 0x42 }))),
		ResultStatus::invalidData);
}


// A SYN with no ACK is answered by a reset with sequence 0, and the acknowledgment is its sequence plus the one of the SYN (RFC 9293
// section 3.10.7.1). The ports are swapped, and the reset has no window and no MSS option.
static void ResetForASynAcknowledgesItsSequence() {
	TcpSegment received;
	received.sourcePort = 5000;
	received.destinationPort = 80;
	received.sequence = 1000U;
	received.flags = TcpSegment::flagSyn;

	TcpSegment reset;
	VHAL_CHECK(TcpSegment::ResetFor(received, reset));
	VHAL_CHECK_EQ(reset.sourcePort, 80);
	VHAL_CHECK_EQ(reset.destinationPort, 5000);
	VHAL_CHECK_EQ(reset.sequence, 0U);
	VHAL_CHECK_EQ(reset.acknowledgment, 1001U);
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset | TcpSegment::flagAcknowledge);
	VHAL_CHECK_EQ(reset.window, 0);
	VHAL_CHECK_EQ(reset.maximumSegmentSize, 0);
	VHAL_CHECK_EQ(reset.data.size(), 0U);
}


// A segment with an ACK is answered with a reset whose sequence is the acknowledgment of the segment, and which has no ACK of its own, even
// though the segment carried data (RFC 9293 section 3.10.7.1).
static void ResetForAnAckWithDataUsesItsAcknowledgment() {
	std::array<uint8, 3> text = { 0x61, 0x62, 0x63 };
	TcpSegment received;
	received.sourcePort = 5000;
	received.destinationPort = 80;
	received.sequence = 5U;
	received.acknowledgment = 777U;
	received.flags = TcpSegment::flagAcknowledge;
	received.data = text;

	TcpSegment reset;
	VHAL_CHECK(TcpSegment::ResetFor(received, reset));
	VHAL_CHECK_EQ(reset.sequence, 777U);
	VHAL_CHECK_EQ(reset.acknowledgment, 0U);
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset);
}


// A FIN is sequence space: the acknowledgment of its reset counts the two bytes of data and the FIN, so 100 + 2 + 1 = 103.
static void ResetForAFinCountsItsSequenceSpace() {
	std::array<uint8, 2> text = { 0x68, 0x69 };
	TcpSegment received;
	received.sourcePort = 5000;
	received.destinationPort = 80;
	received.sequence = 100U;
	received.flags = TcpSegment::flagFin;
	received.data = text;

	TcpSegment reset;
	VHAL_CHECK(TcpSegment::ResetFor(received, reset));
	VHAL_CHECK_EQ(reset.sequence, 0U);
	VHAL_CHECK_EQ(reset.acknowledgment, 103U);
	VHAL_CHECK_EQ(reset.flags, TcpSegment::flagReset | TcpSegment::flagAcknowledge);
}


// A reset is never answered (RFC 9293 section 3.10.7.1): ResetFor returns false and leaves the reset alone.
static void ResetForAResetIsNotAnswered() {
	TcpSegment received;
	received.sourcePort = 5000;
	received.destinationPort = 80;
	received.sequence = 1000U;
	received.flags = TcpSegment::flagReset;

	TcpSegment reset;
	reset.sequence = 42U;
	VHAL_CHECK(!TcpSegment::ResetFor(received, reset));
	VHAL_CHECK_EQ(reset.sequence, 42U);
}


// The sequence length counts the data and one each for SYN and FIN (RFC 9293 section 3.4). The flags are read with Has.
static void CountsTheSequenceSpaceAndReadsTheFlags() {
	TcpSegment segment;
	segment.flags = TcpSegment::flagSyn | TcpSegment::flagFin;
	std::array<uint8, 3> text = { 0x61, 0x62, 0x63 };
	segment.data = text;
	VHAL_CHECK_EQ(segment.SequenceLength(), 5U);
	VHAL_CHECK(segment.Has(TcpSegment::flagSyn));
	VHAL_CHECK(segment.Has(TcpSegment::flagFin));
	VHAL_CHECK(!segment.Has(TcpSegment::flagReset));

	TcpSegment acknowledgment;
	acknowledgment.flags = TcpSegment::flagAcknowledge;
	VHAL_CHECK_EQ(acknowledgment.SequenceLength(), 0U);
	VHAL_CHECK(acknowledgment.Has(TcpSegment::flagAcknowledge));
}


// A buffer shorter than the segment is refused with bufferOverflow, and nothing is written.
static void EncodeRefusesAShortBuffer() {
	std::array<uint8, 3> text = { 0x61, 0x62, 0x63 };
	TcpSegment segment;
	segment.flags = TcpSegment::flagAcknowledge | TcpSegment::flagPush;
	segment.data = text;

	std::array<uint8, 22> buffer{};
	for (uint8& byte : buffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(segment.Encode(sourceAddress, destinationAddress, buffer)), ResultStatus::bufferOverflow);
	VHAL_CHECK(buffer[0] == 0xEE && buffer[21] == 0xEE);
}


// A segment of more than 65535 bytes is refused with outOfRange: 20 + 65516 = 65536 bytes.
static void EncodeRefusesAnOversizedSegment() {
	static std::array<uint8, 65516> hugeData{};
	TcpSegment segment;
	segment.data = hugeData;

	static std::array<uint8, 65536> buffer{};
	VHAL_CHECK_EQ(StatusOf(segment.Encode(sourceAddress, destinationAddress, buffer)), ResultStatus::outOfRange);
}


// A data length so large that the header plus the data wraps size_t is refused with outOfRange, and nothing is written. Without the
// check the sum is 0, which passes the buffer check.
static void EncodeHeaderRefusesADataLengthThatWrapsTheSum() {
	TcpSegment segment;
	segment.flags = TcpSegment::flagAcknowledge;

	std::array<uint8, 64> buffer{};
	for (uint8& byte : buffer) {
		byte = 0xEE;
	}

	std::size_t wrappingLength = std::numeric_limits<std::size_t>::max() - 19U;
	VHAL_CHECK_EQ(StatusOf(segment.EncodeHeader(sourceAddress, destinationAddress, buffer, wrappingLength)), ResultStatus::outOfRange);
	VHAL_CHECK(buffer[0] == 0xEE && buffer[63] == 0xEE);
}


int main() {
	DecodesTheSynWithItsMssOption();
	EncodesTheSynByteExact();
	DecodesTheDataSegmentWithAnOddLength();
	EncodesTheDataSegmentByteExact();
	EncodeHeaderWritesTheHeaderInFrontOfTheData();
	RefusesAShortSegmentAndBadDataOffsets();
	RefusesAChecksumThatDoesNotVerify();
	ReadsTheMssOptionAfterNops();
	SkipsAnUnknownOptionByItsLength();
	DoesNotReadAnOptionBehindTheEnd();
	RefusesAnOptionLengthBelowTwo();
	RefusesAnOptionPastTheHeader();
	RefusesAnMssOptionOfAnotherLength();
	RefusesAKindWithoutItsLength();
	ResetForASynAcknowledgesItsSequence();
	ResetForAnAckWithDataUsesItsAcknowledgment();
	ResetForAFinCountsItsSequenceSpace();
	ResetForAResetIsNotAnswered();
	CountsTheSequenceSpaceAndReadsTheFlags();
	EncodeRefusesAShortBuffer();
	EncodeRefusesAnOversizedSegment();
	EncodeHeaderRefusesADataLengthThatWrapsTheSum();
	return VhalCheck::Finish("TestTcpSegment");
}
