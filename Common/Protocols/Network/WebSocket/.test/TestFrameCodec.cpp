// The shared frame codec (RFC 6455 section 5): header encoding, the incremental header reader, masking, the UTF-8 checker and the
// close code rules. Every byte sequence here is written out by hand from the RFC, not produced by the code under test, and the
// reader is run split at every byte boundary.
#include <VhalCheck.h>
#include <Protocols/Network/WebSocket/WebSocketFrame.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string_view>
#include <vector>


using Frame = WebSocketFrame;
using Reader = WebSocketFrame::Reader;


// Reads one header from bytes in a single Feed. Returns the status and fills header.
static Reader::Status ReadWhole(const std::vector<uint8>& bytes, bool expectMasked, Frame::Header& header, size_t& consumed) {
	Reader reader(expectMasked);
	Reader::Status status = Reader::Status::incomplete;
	consumed = reader.Feed(std::span<const uint8>(bytes), status);
	header = reader.GetHeader();
	return status;
}


// Feeds bytes in chunks of the given size and returns the final status.
static Reader::Status ReadChunked(const std::vector<uint8>& bytes, bool expectMasked, size_t chunk, Frame::Header& header) {
	Reader reader(expectMasked);
	Reader::Status status = Reader::Status::incomplete;
	size_t position = 0;
	while (position < bytes.size()) {
		size_t count = std::min(chunk, bytes.size() - position);
		size_t used = reader.Feed(std::span<const uint8>(bytes.data() + position, count), status);
		position += used;
		if (status != Reader::Status::incomplete) {
			break;
		}
	}

	header = reader.GetHeader();
	return status;
}


// ---------------------------------------------------------------------------------------------------------------------
// Encoding against hand-written bytes

static void EncodesSmallUnmaskedText() {
	Frame::Header header;
	header.fin = true;
	header.opcode = Frame::Opcode::text;
	header.payloadLength = 5;
	std::array<uint8, Frame::kMaxHeaderSize> output{};
	size_t length = Frame::EncodeHeader(std::span<uint8>(output), header);
	VHAL_CHECK_EQ(length, 2);
	VHAL_CHECK(output[0] == 0x81);
	VHAL_CHECK(output[1] == 0x05);
}


// RFC 6455 5.7: "Hello" in a single masked text frame, with the key 37 fa 21 3d.
static void EncodesRfcMaskedHello() {
	Frame::Header header;
	header.fin = true;
	header.opcode = Frame::Opcode::text;
	header.masked = true;
	header.payloadLength = 5;
	header.mask = { 0x37, 0xFA, 0x21, 0x3D };
	std::array<uint8, Frame::kMaxHeaderSize> output{};
	size_t length = Frame::EncodeHeader(std::span<uint8>(output), header);
	VHAL_CHECK_EQ(length, 6);
	const std::array<uint8, 6> expected = { 0x81, 0x85, 0x37, 0xFA, 0x21, 0x3D };
	for (size_t i = 0; i < expected.size(); i++) {
		VHAL_CHECK(output[i] == expected[i]);
	}
}


// RFC 6455 5.7: the 256-byte unmasked binary frame uses the 16-bit length (0x7E, then 01 00).
static void EncodesSixteenBitLength() {
	Frame::Header header;
	header.fin = true;
	header.opcode = Frame::Opcode::binary;
	header.payloadLength = 256;
	std::array<uint8, Frame::kMaxHeaderSize> output{};
	size_t length = Frame::EncodeHeader(std::span<uint8>(output), header);
	VHAL_CHECK_EQ(length, 4);
	VHAL_CHECK(output[0] == 0x82);
	VHAL_CHECK(output[1] == 0x7E);
	VHAL_CHECK(output[2] == 0x01);
	VHAL_CHECK(output[3] == 0x00);
}


// The 64-bit length of 65536 is 00 00 00 00 00 01 00 00 after the 0x7F marker.
static void EncodesSixtyFourBitLengthWithMask() {
	Frame::Header header;
	header.fin = false;
	header.opcode = Frame::Opcode::continuation;
	header.masked = true;
	header.payloadLength = 65536;
	header.mask = { 1, 2, 3, 4 };
	std::array<uint8, Frame::kMaxHeaderSize> output{};
	size_t length = Frame::EncodeHeader(std::span<uint8>(output), header);
	VHAL_CHECK_EQ(length, 14);
	const std::array<uint8, 14> expected = { 0x00, 0xFF, 0, 0, 0, 0, 0, 1, 0, 0, 1, 2, 3, 4 };
	for (size_t i = 0; i < expected.size(); i++) {
		VHAL_CHECK(output[i] == expected[i]);
	}
}


static void EncodeHeaderSizesAtEveryLengthBoundary() {
	VHAL_CHECK_EQ(Frame::GetHeaderSize(0, false), 2);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(125, false), 2);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(126, false), 4);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(65535, false), 4);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(65536, false), 10);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(125, true), 6);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(126, true), 8);
	VHAL_CHECK_EQ(Frame::GetHeaderSize(65536, true), 14);
}


static void EncodeRefusesASmallOutput() {
	Frame::Header header;
	header.opcode = Frame::Opcode::text;
	header.payloadLength = 126;
	std::array<uint8, 3> output{};
	VHAL_CHECK_EQ(Frame::EncodeHeader(std::span<uint8>(output), header), 0);
}


// ---------------------------------------------------------------------------------------------------------------------
// Reading. Each header is run whole and split at every byte.

static void ReadsEveryLengthFormAtEveryByteBoundary() {
	struct Sample {
		std::vector<uint8> bytes;
		bool masked;
		uint64 length;
		size_t headerSize;
	};

	const std::vector<Sample> samples = {
		{ { 0x81, 0x05 }, false, 5, 2 },
		{ { 0x81, 0xFD, 0x37, 0xFA, 0x21, 0x3D }, true, 125, 6 },
		{ { 0x82, 0x7E, 0x01, 0x00 }, false, 256, 4 },
		{ { 0x82, 0xFE, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x78 }, true, 65535, 8 },
		{ { 0x02, 0x7F, 0, 0, 0, 0, 0, 1, 0, 0 }, false, 65536, 10 },
		{ { 0x82, 0xFF, 0, 0, 0, 1, 0, 0, 0, 0, 1, 2, 3, 4 }, true, 4294967296ULL, 14 }
	};

	for (const Sample& sample : samples) {
		bool expectMasked = sample.masked;
		// The split points: the whole header in one feed, and one byte per feed.
		Frame::Header header;
		size_t consumed = 0;
		Reader::Status status = ReadWhole(sample.bytes, expectMasked, header, consumed);
		VHAL_CHECK(status == Reader::Status::complete);
		VHAL_CHECK_EQ(consumed, sample.headerSize);
		VHAL_CHECK_EQ(header.payloadLength, sample.length);
		VHAL_CHECK(header.masked == sample.masked);

		Frame::Header chunkedHeader;
		Reader::Status chunkedStatus = ReadChunked(sample.bytes, expectMasked, 1, chunkedHeader);
		VHAL_CHECK(chunkedStatus == Reader::Status::complete);
		VHAL_CHECK_EQ(chunkedHeader.payloadLength, sample.length);
		VHAL_CHECK(chunkedHeader.masked == sample.masked);
		VHAL_CHECK(chunkedHeader.fin == header.fin);
		VHAL_CHECK(chunkedHeader.opcode == header.opcode);
		VHAL_CHECK(chunkedHeader.mask == header.mask);
	}
}


// Every prefix of a header is incomplete, and the first split point of a two-chunk feed gives the same header.
static void ReadsAnyTwoChunkSplit() {
	std::vector<uint8> bytes = { 0x82, 0xFE, 0x01, 0x00, 0x37, 0xFA, 0x21, 0x3D };
	Frame::Header whole;
	size_t consumed = 0;
	VHAL_CHECK(ReadWhole(bytes, true, whole, consumed) == Reader::Status::complete);
	for (size_t split = 1; split < bytes.size(); split++) {
		Reader reader(true);
		Reader::Status status = Reader::Status::incomplete;
		size_t first = reader.Feed(std::span<const uint8>(bytes.data(), split), status);
		VHAL_CHECK(status == Reader::Status::incomplete);
		VHAL_CHECK_EQ(first, split);
		size_t second = reader.Feed(std::span<const uint8>(bytes.data() + split, bytes.size() - split), status);
		VHAL_CHECK(status == Reader::Status::complete);
		VHAL_CHECK_EQ(first + second, bytes.size());
		VHAL_CHECK_EQ(reader.GetHeader().payloadLength, whole.payloadLength);
		VHAL_CHECK(reader.GetHeader().mask == whole.mask);
	}
}


// The reader stops at the end of the header: payload bytes after it are not consumed.
static void ReaderLeavesThePayloadUnread() {
	std::vector<uint8> bytes = { 0x81, 0x03, 'a', 'b', 'c' };
	Frame::Header header;
	size_t consumed = 0;
	VHAL_CHECK(ReadWhole(bytes, false, header, consumed) == Reader::Status::complete);
	VHAL_CHECK_EQ(consumed, 2);
	VHAL_CHECK_EQ(header.payloadLength, 3);
}


static void ReadsBackAFrameItEncoded() {
	// A continuation needs a message in progress, so it is not read alone here.
	const std::array<Frame::Opcode, 5> opcodes = {
		Frame::Opcode::text, Frame::Opcode::binary, Frame::Opcode::close, Frame::Opcode::ping, Frame::Opcode::pong
	};
	const std::array<uint64, 5> lengths = { 0, 125, 126, 65535, 65536 };
	for (Frame::Opcode opcode : opcodes) {
		for (uint64 length : lengths) {
			if (Frame::IsControl(opcode) && length > Frame::kMaxControlPayload) {
				continue;
			}

			for (int fin = 0; fin < 2; fin++) {
				// Control frames are never fragmented (RFC 6455 5.5), so only a final one is read.
				if (Frame::IsControl(opcode) && fin == 0) {
					continue;
				}

				Frame::Header header;
				header.fin = fin == 1;
				header.opcode = opcode;
				header.masked = true;
				header.payloadLength = length;
				header.mask = { 0xAA, 0xBB, 0xCC, 0xDD };
				std::array<uint8, Frame::kMaxHeaderSize> output{};
				size_t written = Frame::EncodeHeader(std::span<uint8>(output), header);
				std::vector<uint8> bytes(output.begin(), output.begin() + static_cast<std::ptrdiff_t>(written));
				Frame::Header read;
				VHAL_CHECK(ReadChunked(bytes, true, 1, read) == Reader::Status::complete);
				VHAL_CHECK(read.fin == header.fin);
				VHAL_CHECK(read.opcode == header.opcode);
				VHAL_CHECK_EQ(read.payloadLength, length);
				VHAL_CHECK(read.mask == header.mask);
			}
		}
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Protocol errors. Each case is run as a whole header and split at every byte: the error is reported the same way.

static void ExpectHeaderError(const std::vector<uint8>& bytes, bool expectMasked) {
	Frame::Header header;
	size_t consumed = 0;
	VHAL_CHECK(ReadWhole(bytes, expectMasked, header, consumed) == Reader::Status::protocolError);
	VHAL_CHECK(ReadChunked(bytes, expectMasked, 1, header) == Reader::Status::protocolError);
}


static void RejectsReservedBits() {
	ExpectHeaderError({ 0xC1, 0x00 }, false);
	ExpectHeaderError({ 0xA1, 0x00 }, false);
	ExpectHeaderError({ 0x91, 0x00 }, false);
}


static void RejectsMaskBitThatDoesNotMatchTheRole() {
	ExpectHeaderError({ 0x81, 0x85, 0x37, 0xFA, 0x21, 0x3D, 0, 0, 0, 0, 0 }, false);
	ExpectHeaderError({ 0x81, 0x05, 'h', 'e', 'l', 'l', 'o' }, true);
}


static void RejectsUnknownOpcodes() {
	const std::array<uint8, 6> unknown = { 0x3, 0x4, 0x7, 0xB, 0xC, 0xF };
	for (uint8 opcode : unknown) {
		ExpectHeaderError({ static_cast<uint8>(0x80 | opcode), 0x00 }, false);
	}
}


static void RejectsFragmentedAndLongControlFrames() {
	ExpectHeaderError({ 0x09, 0x00 }, false);
	ExpectHeaderError({ 0x88, 0x7E, 0x00, 0x7E }, false);
	ExpectHeaderError({ 0x8A, 0x7D + 1 }, false);
	ExpectHeaderError({ 0x89, 0x7E, 0x00, 0x7E }, false);
}


static void RejectsNonMinimalLengths() {
	ExpectHeaderError({ 0x82, 0x7E, 0x00, 0x7D }, false);
	ExpectHeaderError({ 0x82, 0x7F, 0x80, 0, 0, 0, 0, 0, 0, 0 }, false);
	ExpectHeaderError({ 0x82, 0x7F, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF }, false);
}


static void RejectsContinuationAndNewDataAgainstTheFragmentState() {
	ExpectHeaderError({ 0x00, 0x00 }, false);
	Reader reader(false);
	Reader::Status status = Reader::Status::incomplete;
	std::vector<uint8> startFragment = { 0x01, 0x00 };
	reader.Feed(std::span<const uint8>(startFragment), status);
	VHAL_CHECK(status == Reader::Status::complete);
	std::vector<uint8> newData = { 0x02, 0x00 };
	reader.Feed(std::span<const uint8>(newData), status);
	VHAL_CHECK(status == Reader::Status::protocolError);
}


static void TracksTheFragmentedMessageAcrossHeaders() {
	Reader reader(false);
	Reader::Status status = Reader::Status::incomplete;
	std::vector<uint8> first = { 0x01, 0x00 };
	reader.Feed(std::span<const uint8>(first), status);
	VHAL_CHECK(status == Reader::Status::complete);
	VHAL_CHECK(reader.IsMessageInProgress());

	std::vector<uint8> ping = { 0x89, 0x00 };
	reader.Feed(std::span<const uint8>(ping), status);
	VHAL_CHECK(status == Reader::Status::complete);
	VHAL_CHECK(reader.IsMessageInProgress());

	std::vector<uint8> last = { 0x80, 0x00 };
	reader.Feed(std::span<const uint8>(last), status);
	VHAL_CHECK(status == Reader::Status::complete);
	VHAL_CHECK(!reader.IsMessageInProgress());
}


// ---------------------------------------------------------------------------------------------------------------------
// Masking

// RFC 6455 5.7 masked "Hello": the key 37 fa 21 3d turns 7f 9f 4d 51 58 into "Hello".
static void MaskingIsItsOwnInverseAndHonoursTheOffset() {
	const std::array<uint8, 4> key = { 0x37, 0xFA, 0x21, 0x3D };
	std::array<uint8, 5> data = { 0x7F, 0x9F, 0x4D, 0x51, 0x58 };
	Frame::ApplyMask(std::span<uint8>(data), key, 0);
	const std::string_view expected = "Hello";
	for (size_t i = 0; i < data.size(); i++) {
		VHAL_CHECK(data[i] == static_cast<uint8>(expected[i]));
	}

	// Applied in two parts, the second part starts at its position in the payload.
	std::array<uint8, 5> split = { 0x7F, 0x9F, 0x4D, 0x51, 0x58 };
	Frame::ApplyMask(std::span<uint8>(split.data(), 2), key, 0);
	Frame::ApplyMask(std::span<uint8>(split.data() + 2, 3), key, 2);
	for (size_t i = 0; i < split.size(); i++) {
		VHAL_CHECK(split[i] == static_cast<uint8>(expected[i]));
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// UTF-8 (RFC 3629)

static bool Valid(std::initializer_list<uint8> bytes) {
	std::vector<char> text;
	for (uint8 byte : bytes) {
		text.push_back(static_cast<char>(byte));
	}

	return Frame::IsValidUtf8(std::string_view(text.data(), text.size()));
}


static void ChecksUtf8Ranges() {
	VHAL_CHECK(Valid({ 'a', 'b' }));
	VHAL_CHECK(Valid({ 0xC3, 0xA9 }));
	VHAL_CHECK(Valid({ 0xE2, 0x82, 0xAC }));
	VHAL_CHECK(Valid({ 0xF0, 0x9F, 0x98, 0x80 }));
	VHAL_CHECK(!Valid({ 0xC0, 0x80 }));
	VHAL_CHECK(!Valid({ 0xE0, 0x80, 0x80 }));
	VHAL_CHECK(!Valid({ 0xED, 0xA0, 0x80 }));
	VHAL_CHECK(!Valid({ 0xF4, 0x90, 0x80, 0x80 }));
	VHAL_CHECK(!Valid({ 0xF5, 0x80, 0x80, 0x80 }));
	VHAL_CHECK(!Valid({ 0x80 }));
	VHAL_CHECK(!Valid({ 0xE2, 0x82 }));
}


static void Utf8CheckerCarriesAMultiByteCharacterAcrossFeeds() {
	Frame::Utf8Checker checker;
	VHAL_CHECK(checker.Feed(0xE2));
	VHAL_CHECK(!checker.Complete());
	VHAL_CHECK(checker.Feed(0x82));
	VHAL_CHECK(!checker.Complete());
	VHAL_CHECK(checker.Feed(0xAC));
	VHAL_CHECK(checker.Complete());
	Frame::Utf8Checker surrogate;
	VHAL_CHECK(surrogate.Feed(0xED));
	VHAL_CHECK(!surrogate.Feed(0xA0));
}


// ---------------------------------------------------------------------------------------------------------------------
// Close codes (RFC 6455 7.4)

static void SendableCloseCodesAreTheRegisteredAndPrivateRanges() {
	VHAL_CHECK(Frame::IsSendableCloseCode(1000));
	VHAL_CHECK(Frame::IsSendableCloseCode(1003));
	VHAL_CHECK(Frame::IsSendableCloseCode(1007));
	VHAL_CHECK(Frame::IsSendableCloseCode(1011));
	VHAL_CHECK(Frame::IsSendableCloseCode(3000));
	VHAL_CHECK(Frame::IsSendableCloseCode(4999));
	VHAL_CHECK(!Frame::IsSendableCloseCode(999));
	VHAL_CHECK(!Frame::IsSendableCloseCode(1004));
	VHAL_CHECK(!Frame::IsSendableCloseCode(1005));
	VHAL_CHECK(!Frame::IsSendableCloseCode(1006));
	VHAL_CHECK(!Frame::IsSendableCloseCode(1015));
	VHAL_CHECK(!Frame::IsSendableCloseCode(2999));
	VHAL_CHECK(!Frame::IsSendableCloseCode(5000));
}


static void ControlOpcodesAreTheHighBitOnes() {
	VHAL_CHECK(!Frame::IsControl(Frame::Opcode::continuation));
	VHAL_CHECK(!Frame::IsControl(Frame::Opcode::text));
	VHAL_CHECK(!Frame::IsControl(Frame::Opcode::binary));
	VHAL_CHECK(Frame::IsControl(Frame::Opcode::close));
	VHAL_CHECK(Frame::IsControl(Frame::Opcode::ping));
	VHAL_CHECK(Frame::IsControl(Frame::Opcode::pong));
}


int main() {
	EncodesSmallUnmaskedText();
	EncodesRfcMaskedHello();
	EncodesSixteenBitLength();
	EncodesSixtyFourBitLengthWithMask();
	EncodeHeaderSizesAtEveryLengthBoundary();
	EncodeRefusesASmallOutput();
	ReadsEveryLengthFormAtEveryByteBoundary();
	ReadsAnyTwoChunkSplit();
	ReaderLeavesThePayloadUnread();
	ReadsBackAFrameItEncoded();
	RejectsReservedBits();
	RejectsMaskBitThatDoesNotMatchTheRole();
	RejectsUnknownOpcodes();
	RejectsFragmentedAndLongControlFrames();
	RejectsNonMinimalLengths();
	RejectsContinuationAndNewDataAgainstTheFragmentState();
	TracksTheFragmentedMessageAcrossHeaders();
	MaskingIsItsOwnInverseAndHonoursTheOffset();
	ChecksUtf8Ranges();
	Utf8CheckerCarriesAMultiByteCharacterAcrossFeeds();
	SendableCloseCodesAreTheRegisteredAndPrivateRanges();
	ControlOpcodesAreTheHighBitOnes();
	return VhalCheck::Finish("TestFrameCodec");
}
